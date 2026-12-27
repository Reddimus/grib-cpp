// Runs the real libcurl transport against a loopback HTTP server.

#include "grib/extract.hpp"
#include "grib/http_client.hpp"
#include "grib/retry.hpp"
#include "grib/sidecar.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <gtest/gtest.h>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

#ifdef _WIN32
using Socket = SOCKET;
using AddressLength = int;
constexpr Socket kInvalidSocket = INVALID_SOCKET;
constexpr int kShutdownBoth = SD_BOTH;
void close_socket(Socket socket) {
	(void)::closesocket(socket);
}
void initialize_sockets() {
	struct Winsock {
		Winsock() {
			WSADATA data{};
			if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) {
				throw std::runtime_error("WSAStartup() failed");
			}
		}
		~Winsock() { (void)::WSACleanup(); }
	};
	static const Winsock initialized;
}
#else
using Socket = int;
using AddressLength = socklen_t;
constexpr Socket kInvalidSocket = -1;
constexpr int kShutdownBoth = SHUT_RDWR;
void close_socket(Socket socket) {
	(void)::close(socket);
}
void initialize_sockets() {}
#endif
using SocketIoResult = decltype(::recv(Socket{}, nullptr, 0, 0));

class NoProxyEnvironment : public testing::Environment {
	void SetUp() override {
#ifdef _WIN32
		(void)::_putenv_s("NO_PROXY", "127.0.0.1");
		(void)::_putenv_s("no_proxy", "127.0.0.1");
#else
		(void)::setenv("NO_PROXY", "127.0.0.1", 1);
		(void)::setenv("no_proxy", "127.0.0.1", 1);
#endif
	}
};
[[maybe_unused]] testing::Environment* const kNoProxy =
	testing::AddGlobalTestEnvironment(new NoProxyEnvironment);

struct RecordedRequest {
	std::string method;
	std::string target;
	std::map<std::string, std::string> headers; // lower-case names
	std::string body;
};

/// Accepts connections on 127.0.0.1, records each request, and replies with a
/// fixed response.
class LoopbackServer {
public:
	explicit LoopbackServer(std::string response) : response_(std::move(response)) {
		initialize_sockets();
		listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
		sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		address.sin_port = 0;
		AddressLength length = sizeof(address);
		if (listener_ == kInvalidSocket ||
			::bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
			::listen(listener_, 8) != 0 ||
			::getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
			if (listener_ != kInvalidSocket) {
				close_socket(listener_);
			}
			throw std::runtime_error("Failed to start loopback HTTP server");
		}
		port_ = ntohs(address.sin_port);
		thread_ = std::thread([this] { serve(); });
	}

	~LoopbackServer() {
		stopping_ = true;
		::shutdown(listener_, kShutdownBoth);
		close_socket(listener_);
		thread_.join();
	}

	LoopbackServer(const LoopbackServer&) = delete;
	LoopbackServer& operator=(const LoopbackServer&) = delete;

	[[nodiscard]] std::string base_url() const {
		return "http://127.0.0.1:" + std::to_string(port_) + "/trade-api/v2";
	}

	[[nodiscard]] RecordedRequest last() const {
		const std::scoped_lock lock(mutex_);
		return requests_.empty() ? RecordedRequest{} : requests_.back();
	}

	[[nodiscard]] std::size_t count() const {
		const std::scoped_lock lock(mutex_);
		return requests_.size();
	}

private:
	void serve() {
		while (!stopping_) {
			const Socket connection = ::accept(listener_, nullptr, nullptr);
			if (connection == kInvalidSocket) {
				return;
			}
			handle(connection);
			close_socket(connection);
		}
	}

	void handle(Socket connection) {
		std::string data;
		std::array<char, 4096> buffer{};
		std::size_t header_end = std::string::npos;
		while ((header_end = data.find("\r\n\r\n")) == std::string::npos) {
			const SocketIoResult received =
				::recv(connection, buffer.data(), static_cast<int>(buffer.size()), 0);
			if (received <= 0) {
				return;
			}
			data.append(buffer.data(), static_cast<std::size_t>(received));
		}

		RecordedRequest request;
		const std::string head = data.substr(0, header_end);
		const std::size_t line_end = head.find("\r\n");
		const std::string request_line = head.substr(0, line_end);
		request.method = request_line.substr(0, request_line.find(' '));
		const std::size_t target_start = request.method.size() + 1;
		request.target = request_line.substr(target_start, request_line.rfind(' ') - target_start);
		std::size_t position = line_end == std::string::npos ? head.size() : line_end + 2;
		while (position < head.size()) {
			const std::size_t next = std::min(head.find("\r\n", position), head.size());
			const std::string line = head.substr(position, next - position);
			const std::size_t colon = line.find(':');
			if (colon != std::string::npos) {
				std::string name = line.substr(0, colon);
				std::transform(name.begin(), name.end(), name.begin(),
							   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				request.headers[name] = line.substr(line.find_first_not_of(' ', colon + 1));
			}
			position = next + 2;
		}

		const std::size_t length = request.headers.contains("content-length")
									   ? std::stoul(request.headers["content-length"])
									   : 0;
		request.body = data.substr(header_end + 4);
		while (request.body.size() < length) {
			const SocketIoResult received =
				::recv(connection, buffer.data(), static_cast<int>(buffer.size()), 0);
			if (received <= 0) {
				break;
			}
			request.body.append(buffer.data(), static_cast<std::size_t>(received));
		}
		{
			const std::scoped_lock lock(mutex_);
			requests_.push_back(request);
		}

#ifdef SO_NOSIGPIPE
		const int no_sigpipe = 1;
		(void)::setsockopt(connection, SOL_SOCKET, SO_NOSIGPIPE, &no_sigpipe, sizeof(no_sigpipe));
#endif
#ifdef MSG_NOSIGNAL
		constexpr int kSendFlags = MSG_NOSIGNAL;
#else
		constexpr int kSendFlags = 0;
#endif
		std::size_t sent = 0;
		while (sent < response_.size()) {
			const int chunk =
				static_cast<int>(std::min(response_.size() - sent, std::size_t{65536}));
			const SocketIoResult written =
				::send(connection, response_.data() + sent, chunk, kSendFlags);
			if (written <= 0) {
				return;
			}
			sent += static_cast<std::size_t>(written);
		}
	}

	std::string response_;
	Socket listener_{kInvalidSocket};
	std::uint16_t port_{0};
	std::atomic<bool> stopping_{false};
	std::thread thread_;
	mutable std::mutex mutex_;
	std::vector<RecordedRequest> requests_;
};

std::string http_response(int status, std::string_view body, std::string_view extra = {}) {
	return "HTTP/1.1 " + std::to_string(status) +
		   " Status\r\nContent-Length: " + std::to_string(body.size()) +
		   "\r\nConnection: close\r\n" + std::string(extra) + "\r\n" + std::string(body);
}

TEST(HttpClient, PreservesBodyAndEmptyHeaders) {
	LoopbackServer server(http_response(200, "hello", "X-Empty:   \r\n"));
	grib::HttpClient client({.base_url = server.base_url()});
	const grib::Result<grib::HttpResponse> result = client.get("/weather");
	ASSERT_TRUE(result);
	EXPECT_EQ(result->body, "hello");
	ASSERT_FALSE(result->headers.empty());
	EXPECT_EQ(result->headers.back().first, "X-Empty");
	EXPECT_EQ(result->headers.back().second, "");
}
TEST(HttpClient, BoundsDecompressedResponses) {
	LoopbackServer server(http_response(200, "12345"));
	grib::HttpClient client({.base_url = server.base_url(), .max_response_bytes = 4});
	const grib::Result<grib::HttpResponse> result = client.get("/weather");
	ASSERT_FALSE(result);
	EXPECT_EQ(result.error().code, grib::ErrorCode::InvalidRequest);
}
TEST(HttpClient, ZeroBodyLimitAllowsLargerResponses) {
	LoopbackServer server(http_response(200, "12345"));
	grib::HttpClient client({.base_url = server.base_url(), .max_response_bytes = 0});
	ASSERT_TRUE(client.get("/weather"));
}
TEST(HttpClient, RejectsMovedFromClientsAndNonHttpProtocols) {
	grib::HttpClient first({.base_url = ""});
	grib::HttpClient second(std::move(first));
	EXPECT_FALSE(first.get("/weather"));
	EXPECT_TRUE(first.config().base_url.empty());
	EXPECT_FALSE(second.get("file:///etc/hosts"));
	EXPECT_FALSE(second.get("https:/example.invalid/a"));
	EXPECT_FALSE(second.get(std::string("http://example.com/\0ignored", 27)));
}

TEST(HttpClient, RelativeQueriesMayContainUrls) {
	LoopbackServer server(http_response(200, "{}"));
	grib::HttpClient client({.base_url = server.base_url()});
	ASSERT_TRUE(client.get("/weather?reference=https://example.com"));
	EXPECT_EQ(server.last().target, "/trade-api/v2/weather?reference=https://example.com");
}

TEST(HttpRange, RejectsOverflowAndIgnoredRanges) {
	LoopbackServer server(http_response(200, "wrong"));
	grib::HttpClient client({.base_url = server.base_url()});
	const grib::Result<grib::HttpResponse> overflow =
		client.get_range("/file", std::numeric_limits<std::uint64_t>::max(), 2);
	ASSERT_FALSE(overflow);
	EXPECT_EQ(overflow.error().code, grib::ErrorCode::InvalidRequest);
	EXPECT_EQ(server.count(), 0U);
	EXPECT_FALSE(client.get_range("/file", 5, 3));
	EXPECT_EQ(server.count(), 1U);
}
TEST(HttpRange, VerifiesContentRangeAndRequest) {
	LoopbackServer server(http_response(206, "abc", "Content-Range: bytes 5-7/10\r\n"));
	grib::HttpClient client({.base_url = server.base_url()});
	const grib::Result<grib::HttpResponse> response = client.get_range("/file", 5, 3);
	ASSERT_TRUE(response);
	EXPECT_EQ(response->body, "abc");
	EXPECT_EQ(server.last().headers.at("range"), "bytes=5-7");
}
TEST(HttpRange, RejectsMismatchedOffsets) {
	LoopbackServer server(http_response(206, "abc", "Content-Range: bytes 0-2/10\r\n"));
	grib::HttpClient client({.base_url = server.base_url()});
	EXPECT_FALSE(client.get_range("/file", 5, 3));
	EXPECT_EQ(server.count(), 1U);
}

TEST(HttpRange, RejectsPrematurePartialResponses) {
	LoopbackServer server(http_response(206, "ab", "Content-Range: bytes 5-6/10\r\n"));
	grib::HttpClient client({.base_url = server.base_url()});
	EXPECT_FALSE(client.get_range("/file", 5, 3));
	EXPECT_EQ(server.count(), 1U);
}
TEST(HttpRange, RetryWrapperRetainsRangeAcrossAttempts) {
	LoopbackServer server(http_response(503, "busy"));
	grib::HttpClient client({.base_url = server.base_url()});
	grib::RetryPolicy policy{.initial_delay = std::chrono::milliseconds{0}};
	grib::RetryingClient retry(client, policy);
	const grib::Result<grib::HttpResponse> result = retry.get_range("/file", 5, 3);
	ASSERT_TRUE(result);
	EXPECT_EQ(result->status_code, 503);
	EXPECT_EQ(server.count(), 3);
	EXPECT_EQ(server.last().headers.at("range"), "bytes=5-7");
}
TEST(HttpRange, OpenEndedResponsesMustReachKnownEof) {
	LoopbackServer short_server(http_response(206, "abc", "Content-Range: bytes 5-7/10\r\n"));
	grib::HttpClient client({.base_url = short_server.base_url()});
	EXPECT_FALSE(client.get_range("/file", 5, 0));
	EXPECT_EQ(short_server.count(), 1U);
	LoopbackServer unknown(http_response(206, "abc", "Content-Range: bytes 5-7/*\r\n"));
	grib::HttpClient unknown_client({.base_url = unknown.base_url()});
	EXPECT_FALSE(unknown_client.get_range("/file", 5, 0));
	EXPECT_EQ(unknown.count(), 1U);
	LoopbackServer complete(http_response(206, "abcde", "Content-Range: bytes 5-9/10\r\n"));
	grib::HttpClient complete_client({.base_url = complete.base_url()});
	EXPECT_TRUE(complete_client.get_range("/file", 5, 0));
}

TEST(HttpRange, RejectsDuplicateContentRangeHeaders) {
	LoopbackServer server(http_response(
		206, "abc", "Content-Range: bytes 5-7/10\r\nContent-Range: bytes 5-7/10\r\n"));
	grib::HttpClient client({.base_url = server.base_url()});
	EXPECT_FALSE(client.get_range("/file", 5, 3));
	EXPECT_EQ(server.count(), 1U);
}

TEST(HttpRange, NonStatusHttpHeaderDoesNotResetAccumulatedHeaders) {
	LoopbackServer server(http_response(
		206, "abc",
		"Content-Range: bytes 5-7/10\r\nHTTP/foo: bar\r\nContent-Range: bytes 5-7/10\r\n"));
	grib::HttpClient client({.base_url = server.base_url()});
	EXPECT_FALSE(client.get_range("/file", 5, 3));
	EXPECT_EQ(server.count(), 1U);
}

TEST(FetchRecords, CoalescesNearbyEntriesIntoSingleHttpRange) {
	// Payload bytes 10..29 (20 bytes): entry 0 at [10..15) = "AAAAA", gap [15..20) = ".....",
	// entry 1 at [20..30) = "BBBBBBBBBB".
	const std::string body = "AAAAA.....BBBBBBBBBB";
	LoopbackServer server(http_response(206, body, "Content-Range: bytes 10-29/100\r\n"));
	grib::HttpClient client({.base_url = server.base_url()});

	std::vector<grib::GribIndexEntry> entries(2);
	entries[0].offset = 20;
	entries[0].length = 10;
	entries[0].param = "B";
	entries[1].offset = 10;
	entries[1].length = 5;
	entries[1].param = "A";

	const grib::Result<std::vector<grib::FetchedRecord>> records = grib::fetch_records(
		client, "/model.grib2", entries, grib::CoalesceOptions{.max_gap_bytes = 16});
	ASSERT_TRUE(records.has_value()) << records.error().message;
	EXPECT_EQ(server.count(), 1U);
	EXPECT_EQ(server.last().headers.at("range"), "bytes=10-29");
	ASSERT_EQ(records->size(), 2U);
	EXPECT_EQ((*records)[0].entry.param, "A");
	EXPECT_EQ((*records)[0].bytes, "AAAAA");
	EXPECT_EQ((*records)[1].entry.param, "B");
	EXPECT_EQ((*records)[1].bytes, "BBBBBBBBBB");
}

TEST(HttpClient, RedirectDiscardsIntermediateBodyAndHonorsSmallLimit) {
	LoopbackServer target(http_response(200, "real"));
	LoopbackServer redirector(http_response(
		302, "<html><head><title>302 Found</title></head><body>Redirecting to target</body></html>",
		"Location: " + target.base_url() + "/final\r\n"));
	grib::HttpClient client({.base_url = redirector.base_url(), .max_response_bytes = 8});
	const grib::Result<grib::HttpResponse> result = client.get("/start");
	ASSERT_TRUE(result.has_value()) << result.error().message;
	EXPECT_EQ(result->status_code, 200);
	EXPECT_EQ(result->body, "real");
}

TEST(HttpRange, RedirectWithBodyPreservesValidContentRange) {
	LoopbackServer target(http_response(206, "abc", "Content-Range: bytes 5-7/10\r\n"));
	LoopbackServer redirector(http_response(302, "<html>Moved temporarily</html>",
											"Location: " + target.base_url() + "/model.grib2\r\n"));
	grib::HttpClient client({.base_url = redirector.base_url()});
	const grib::Result<grib::HttpResponse> response = client.get_range("/model.grib2", 5, 3);
	ASSERT_TRUE(response.has_value()) << response.error().message;
	EXPECT_EQ(response->status_code, 206);
	EXPECT_EQ(response->body, "abc");
	EXPECT_EQ(target.last().headers.at("range"), "bytes=5-7");
}

TEST(HttpRange, RedirectBodiesShareOneMiBIndependentOfResponseLimit) {
	const std::string half(512U * 1024U, 'x');
	LoopbackServer target(http_response(206, "abc", "Content-Range: bytes 5-7/10\r\n"));
	LoopbackServer second(http_response(302, half, "Location: " + target.base_url() + "\r\n"));
	LoopbackServer first(http_response(307, half, "Location: " + second.base_url() + "\r\n"));
	LoopbackServer extra("HTTP/1.1 302 Found\r\nLocation: " + first.base_url() +
						 "\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nx\r\n0\r\n\r\n");

	grib::HttpClient tiny({.base_url = first.base_url(), .max_response_bytes = 3});
	const grib::Result<grib::HttpResponse> accepted = tiny.get_range("/start", 5, 3);
	ASSERT_TRUE(accepted) << accepted.error().message;
	EXPECT_EQ(accepted->body, "abc");

	for (const std::size_t limit : {grib::HttpClientConfig{}.max_response_bytes, std::size_t{0}}) {
		grib::HttpClient client({.base_url = extra.base_url(), .max_response_bytes = limit});
		const grib::Result<grib::HttpResponse> rejected = client.get_range("/start", 5, 3);
		ASSERT_FALSE(rejected);
		EXPECT_EQ(rejected.error().code, grib::ErrorCode::InvalidRequest);
	}
	EXPECT_EQ(target.count(), 1U);
}

TEST(HttpClient, CapsRelativeRedirectLoops) {
	LoopbackServer loop(http_response(302, "", "Location: /again\r\n"));
	grib::HttpClient client({.base_url = loop.base_url()});
	const grib::Result<grib::HttpResponse> result = client.get("/start");
	ASSERT_FALSE(result);
	EXPECT_EQ(result.error().code, grib::ErrorCode::NetworkError);
	EXPECT_EQ(loop.last().target, "/again");
	EXPECT_EQ(loop.count(), 11U);
}

TEST(HttpClient, StatusReasonColonDoesNotCreateFakeHeader) {
	LoopbackServer server("HTTP/1.1 200 OK: ready\r\nContent-Length: 2\r\nConnection: close\r\n"
						  "X-Real: ok\r\n\r\nhi");
	grib::HttpClient client({.base_url = server.base_url()});
	const grib::Result<grib::HttpResponse> result = client.get("/status");
	ASSERT_TRUE(result.has_value()) << result.error().message;
	EXPECT_EQ(result->body, "hi");
	for (const auto& [name, value] : result->headers) {
		EXPECT_FALSE(name.starts_with("HTTP/")) << "unexpected header: " << name << ": " << value;
	}
}
} // namespace
