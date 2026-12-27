#include "grib/http_client.hpp"
#include "grib/sidecar.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <curl/curl.h>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace grib {
namespace {

constexpr std::size_t kMaxHeaderBytes = 256U * 1024U;
constexpr std::size_t kMaxRedirectBodyBytes = 1U * 1024U * 1024U;
constexpr int kMaxRedirects = 10;

bool is_ascii_alpha(char ch) noexcept {
	return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool is_ascii_digit(char ch) noexcept {
	return ch >= '0' && ch <= '9';
}

std::optional<int> parse_http_status_line(std::string_view line) noexcept {
	if (!line.starts_with("HTTP/")) {
		return std::nullopt;
	}
	std::size_t pos = 5;
	if (pos >= line.size() || !is_ascii_digit(line[pos])) {
		return std::nullopt;
	}
	while (pos < line.size() && is_ascii_digit(line[pos])) {
		++pos;
	}
	if (pos < line.size() && line[pos] == '.') {
		++pos;
		if (pos >= line.size() || !is_ascii_digit(line[pos])) {
			return std::nullopt;
		}
		while (pos < line.size() && is_ascii_digit(line[pos])) {
			++pos;
		}
	}
	if (pos + 4 > line.size() || line[pos] != ' ') {
		return std::nullopt;
	}
	++pos;
	const std::size_t code_pos = pos;
	for (int i = 0; i < 3; ++i, ++pos) {
		if (!is_ascii_digit(line[pos])) {
			return std::nullopt;
		}
	}
	if (pos != line.size() && line[pos] != ' ' && line[pos] != '\r' && line[pos] != '\n') {
		return std::nullopt;
	}
	return (line[code_pos] - '0') * 100 + (line[code_pos + 1] - '0') * 10 +
		   (line[code_pos + 2] - '0');
}

bool is_redirect_status(int status) noexcept {
	return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

bool is_absolute_url(std::string_view value) {
	const std::size_t end = value.find("://");
	if (end == std::string_view::npos || end == 0 || !is_ascii_alpha(value.front())) {
		return false;
	}
	return value.substr(0, end).find_first_not_of(
			   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+.-") ==
		   std::string_view::npos;
}

class CurlRuntime {
public:
	CurlRuntime() : status_(curl_global_init(CURL_GLOBAL_DEFAULT)) {}
	~CurlRuntime() {
		if (status_ == CURLE_OK) {
			curl_global_cleanup();
		}
	}
	CurlRuntime(const CurlRuntime&) = delete;
	CurlRuntime& operator=(const CurlRuntime&) = delete;
	[[nodiscard]] CURLcode status() const noexcept { return status_; }

private:
	CURLcode status_;
};

std::shared_ptr<const CurlRuntime> runtime() {
	static const std::shared_ptr<const CurlRuntime> value = std::make_shared<const CurlRuntime>();
	return value;
}

bool iequals_ascii(std::string_view a, std::string_view b) noexcept {
	if (a.size() != b.size()) {
		return false;
	}
	for (std::size_t i = 0; i < a.size(); ++i) {
		const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] + ('a' - 'A')) : a[i];
		const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] + ('a' - 'A')) : b[i];
		if (ca != cb) {
			return false;
		}
	}
	return true;
}

bool has_http_scheme(std::string_view url) noexcept {
	return (url.size() >= 7 && iequals_ascii(url.substr(0, 7), "http://")) ||
		   (url.size() >= 8 && iequals_ascii(url.substr(0, 8), "https://"));
}

bool is_https_url(std::string_view url) noexcept {
	return url.size() >= 8 && iequals_ascii(url.substr(0, 8), "https://");
}

struct ResponseSink {
	HttpResponse response{};
	std::size_t limit{0};
	std::size_t header_bytes{0};
	std::size_t redirect_body_bytes{0};
	int current_status{0};
	bool redirecting{false};
	bool body_overflowed{false};
	bool header_overflowed{false};
};

// Libcurl's C stack must never unwind through a C++ allocation failure.
template <typename Handler>
std::size_t curl_callback_bridge(char* data, std::size_t size, std::size_t count, void* userdata,
								 Handler&& handler) noexcept {
	if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size) {
		return 0;
	}
	const std::size_t bytes = size * count;
	ResponseSink& sink = *static_cast<ResponseSink*>(userdata);
	try {
		return handler(sink, std::string_view(data, bytes)) ? bytes : 0;
	} catch (...) {
		return 0;
	}
}

std::size_t write_callback(char* data, std::size_t size, std::size_t count,
						   void* userdata) noexcept {
	return curl_callback_bridge(
		data, size, count, userdata, [](ResponseSink& sink, std::string_view chunk) {
			if (sink.redirecting) {
				if (chunk.size() > kMaxRedirectBodyBytes - sink.redirect_body_bytes) {
					sink.body_overflowed = true;
					return false;
				}
				sink.redirect_body_bytes += chunk.size();
				return true;
			}
			if (sink.limit > 0 && chunk.size() > sink.limit - sink.response.body.size()) {
				sink.body_overflowed = true;
				return false;
			}
			sink.response.body.append(chunk.data(), chunk.size());
			return true;
		});
}

std::size_t header_callback(char* data, std::size_t size, std::size_t count,
							void* userdata) noexcept {
	return curl_callback_bridge(
		data, size, count, userdata, [](ResponseSink& sink, std::string_view line) {
			if (const std::optional<int> status = parse_http_status_line(line)) {
				if (line.size() > kMaxHeaderBytes) {
					sink.header_overflowed = true;
					return false;
				}
				sink.response.headers.clear();
				sink.response.body.clear();
				sink.header_bytes = line.size();
				sink.current_status = *status;
				sink.redirecting = false;
				return true;
			}
			if (line.size() > kMaxHeaderBytes - sink.header_bytes) {
				sink.header_overflowed = true;
				return false;
			}
			sink.header_bytes += line.size();
			const std::size_t colon = line.find(':');
			if (colon != std::string_view::npos) {
				const std::string_view name = line.substr(0, colon);
				const std::string_view raw = line.substr(colon + 1);
				const std::size_t start = raw.find_first_not_of(" \t\r\n");
				const std::size_t end = raw.find_last_not_of(" \t\r\n");
				const std::string_view value = start == std::string_view::npos
												   ? std::string_view{}
												   : raw.substr(start, end - start + 1);
				if (is_redirect_status(sink.current_status) && iequals_ascii(name, "location") &&
					!value.empty()) {
					sink.redirecting = true;
				}
				sink.response.headers.emplace_back(name, value);
			}
			return true;
		});
}

// Automatic following can hide intermediate bodies from the write callback.
// Let libcurl resolve each Location, but share one byte budget and timeout.
CURLcode perform_with_redirects(CURL* curl, const ResponseSink& sink,
								std::chrono::seconds timeout) {
	using Clock = std::chrono::steady_clock;
	const Clock::time_point start = Clock::now();
	const std::chrono::milliseconds budget =
		std::min(timeout, std::chrono::seconds{std::numeric_limits<long>::max() / 1000});
	for (int redirects = 0;; ++redirects) {
		if (budget.count() > 0) {
			const std::chrono::milliseconds remaining =
				budget -
				std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
			if (remaining.count() <= 0) {
				return CURLE_OPERATION_TIMEDOUT;
			}
			const CURLcode timer =
				curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(remaining.count()));
			if (timer != CURLE_OK) {
				return timer;
			}
		}
		const CURLcode result = curl_easy_perform(curl);
		if (result != CURLE_OK || !sink.redirecting) {
			return result;
		}
		if (redirects == kMaxRedirects) {
			return CURLE_TOO_MANY_REDIRECTS;
		}
		char* next = nullptr;
		if (curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &next) != CURLE_OK || !next) {
			return CURLE_URL_MALFORMAT;
		}
		const CURLcode follow = curl_easy_setopt(curl, CURLOPT_URL, next);
		if (follow != CURLE_OK) {
			return follow;
		}
	}
}

bool invalid_header(std::string_view value) {
	return value.find_first_of(std::string_view{"\r\n\0", 3}) != std::string_view::npos;
}

bool validate_content_range(const HttpResponse& response, std::uint64_t offset,
							std::uint64_t length) {
	std::string_view content_range;
	std::size_t range_header_count = 0;
	for (const auto& [name, value] : response.headers) {
		if (iequals_ascii(name, "content-range")) {
			content_range = value;
			++range_header_count;
		}
	}
	if (range_header_count != 1 || !content_range.starts_with("bytes ") || response.body.empty()) {
		return false;
	}
	content_range.remove_prefix(6);
	std::uint64_t first = 0;
	std::uint64_t last = 0;
	const char* const end = content_range.data() + content_range.size();
	const std::from_chars_result begin_result =
		std::from_chars(content_range.data(), content_range.data() + content_range.size(), first);
	if (begin_result.ec != std::errc{} || begin_result.ptr == end || *begin_result.ptr != '-') {
		return false;
	}
	const std::from_chars_result end_result = std::from_chars(begin_result.ptr + 1, end, last);
	const std::uint64_t body_size = static_cast<std::uint64_t>(response.body.size());
	if (end_result.ec != std::errc{} || end_result.ptr == end || *end_result.ptr != '/' ||
		first != offset || last < first || last - first != body_size - 1 ||
		(length > 0 && body_size > length)) {
		return false;
	}
	const std::string_view total(end_result.ptr + 1,
								 static_cast<std::size_t>(end - end_result.ptr - 1));
	if (total == "*") {
		return length != 0 && body_size == length;
	}
	std::uint64_t size = 0;
	const std::from_chars_result total_result =
		std::from_chars(total.data(), total.data() + total.size(), size);
	if (total_result.ec != std::errc{} || total_result.ptr != end || size <= last) {
		return false;
	}
	const std::uint64_t expected_last =
		length == 0 ? size - 1 : std::min(offset + (length - 1), size - 1);
	return last == expected_last;
}

} // namespace

struct HttpClient::Impl {
	// Kept alive until after this instance's easy handle has been closed.
	std::shared_ptr<const CurlRuntime> global{runtime()};
	HttpClientConfig config;
	CURL* curl{global->status() == CURLE_OK ? curl_easy_init() : nullptr};
	explicit Impl(HttpClientConfig value) : config(std::move(value)) {}
	~Impl() {
		if (curl != nullptr) {
			curl_easy_cleanup(curl);
		}
	}
	Impl(const Impl&) = delete;
	Impl& operator=(const Impl&) = delete;
};

HttpClient::HttpClient(HttpClientConfig config)
	: impl_(std::make_unique<Impl>(std::move(config))) {}
HttpClient::~HttpClient() = default;
HttpClient::HttpClient(HttpClient&&) noexcept = default;
HttpClient& HttpClient::operator=(HttpClient&&) noexcept = default;

Result<HttpResponse> HttpClient::perform(std::string_view path, const char* range) const {
	if (!impl_ || impl_->curl == nullptr) {
		return std::unexpected(Error::network("CURL not initialized"));
	}
	const HttpClientConfig& config = impl_->config;
	const std::string url =
		is_absolute_url(path) ? std::string(path) : config.base_url + std::string(path);
	if (url.empty() || url.find('\0') != std::string::npos || !has_http_scheme(url) ||
		invalid_header(config.user_agent) || config.timeout < std::chrono::seconds::zero()) {
		return std::unexpected(Error::invalid_request("Invalid URL, header, or timeout"));
	}
	using Headers = std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)>;
	const std::string accept = "Accept: application/octet-stream";
	const Headers headers(curl_slist_append(nullptr, accept.c_str()), &curl_slist_free_all);
	if (!headers) {
		return std::unexpected(Error::network("Could not allocate HTTP headers"));
	}
	ResponseSink sink{.response = {},
					  .limit = config.max_response_bytes,
					  .header_bytes = 0,
					  .redirect_body_bytes = 0,
					  .current_status = 0,
					  .redirecting = false,
					  .body_overflowed = false,
					  .header_overflowed = false};
	CURL* curl = impl_->curl;
	curl_easy_reset(curl);
	const long verify = config.verify_ssl ? 1L : 0L;
	const char* const protocols = is_https_url(url) ? "https" : "http,https";
	const bool configured =
		curl_easy_setopt(curl, CURLOPT_URL, url.c_str()) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, protocols) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &write_callback) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, &header_callback) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_HEADERDATA, &sink) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get()) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_USERAGENT, config.user_agent.c_str()) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_RANGE, range) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, range ? "identity" : "") == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, verify) == CURLE_OK &&
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, verify * 2L) == CURLE_OK;
	if (!configured) {
		return std::unexpected(Error::network("libcurl rejected a required option"));
	}
	const CURLcode result = perform_with_redirects(curl, sink, config.timeout);
	if (sink.header_overflowed) {
		return std::unexpected(
			Error::invalid_request("Response headers exceeded internal safety limit"));
	}
	if (sink.body_overflowed) {
		if (sink.redirecting) {
			return std::unexpected(Error::invalid_request("Redirect bodies exceeded 1 MiB total"));
		}
		return std::unexpected(
			Error::invalid_request("Response exceeded HttpClientConfig::max_response_bytes"));
	}
	if (result == CURLE_OPERATION_TIMEDOUT) {
		return std::unexpected(Error::timeout(curl_easy_strerror(result)));
	}
	if (result != CURLE_OK) {
		return std::unexpected(Error::network(curl_easy_strerror(result)));
	}
	long status = 0;
	if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status < 0 ||
		status > std::numeric_limits<std::int16_t>::max()) {
		return std::unexpected(Error::network("libcurl returned an invalid HTTP status"));
	}
	sink.response.status_code = static_cast<std::int16_t>(status);
	return std::move(sink.response);
}

Result<HttpResponse> HttpClient::get(std::string_view path) const {
	return perform(path, nullptr);
}

Result<HttpResponse> HttpClient::get_range(std::string_view path, std::uint64_t offset,
										   std::uint64_t length) const {
	if (!validate_byte_range(offset, length)) {
		return std::unexpected(Error::invalid_request("Byte range overflow"));
	}
	std::string range = std::to_string(offset) + "-";
	if (length > 0) {
		range += std::to_string(offset + (length - 1));
	}
	Result<HttpResponse> response = perform(path, range.c_str());
	if (response && response->status_code >= 200 && response->status_code < 300 &&
		response->status_code != 206) {
		return std::unexpected(Error::network("Server ignored the requested byte range"));
	}
	if (response && response->status_code == 206 &&
		!validate_content_range(*response, offset, length)) {
		return std::unexpected(Error::network("Invalid Content-Range response"));
	}
	return response;
}

const HttpClientConfig& HttpClient::config() const noexcept {
	if (impl_) {
		return impl_->config;
	}
	static const HttpClientConfig moved_from{.base_url = {}, .user_agent = {}};
	return moved_from;
}

} // namespace grib
