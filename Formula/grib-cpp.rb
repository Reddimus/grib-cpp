# Homebrew formula for grib-cpp (Linux and macOS).
# Stages all upstream archives offline via resource blocks so configure and
# build execute without network access inside the Homebrew sandbox.
class GribCpp < Formula
  desc "C++23 GRIB2 byte-range sidecar, HTTP range fetch, and static ecCodes SDK"
  homepage "https://github.com/Reddimus/grib-cpp"
  url "https://github.com/Reddimus/grib-cpp/archive/refs/tags/v0.3.1.tar.gz"
  sha256 "96c13297ce9143055446e7a57c186133b1cd820d1f77b71a747d516ef9a70370"
  license "MIT"
  head "https://github.com/Reddimus/grib-cpp.git", branch: "main"

  depends_on "cmake" => [:build, :test]
  depends_on "python@3.13" => :build
  depends_on "curl"
  depends_on "libpng"
  depends_on "openjpeg"
  depends_on "zlib"

  resource "glaze" do
    url "https://github.com/stephenberry/glaze/archive/refs/tags/v9.1.0.tar.gz"
    sha256 "55f8a675397c505f9bee6c160e1c26b0085868f185d04d7a7727531fdbff4bd4"
  end

  resource "eccodes" do
    url "https://github.com/ecmwf/eccodes/archive/refs/tags/2.50.0.tar.gz"
    sha256 "f78321e45f3bc7d1ba95ba3efaab2e3cc78ca2a97eefdaae5a85026e06c162c9"
  end

  resource "libaec" do
    url "https://github.com/MathisRosenhauer/libaec/archive/refs/tags/v1.1.8.tar.gz"
    sha256 "7f99d00fdc3217de5204f40a1eb35ba24b7efac4321df5ed1967f0c34f486c09"
  end

  resource "ecbuild" do
    url "https://github.com/ecmwf/ecbuild/archive/refs/tags/3.16.0.tar.gz"
    sha256 "69442e80ea6b221c56083ad51cc88596524cef9d59df5ff47148517eeeb1d55f"
  end

  def install
    deps = buildpath/"deps"
    %w[glaze eccodes libaec ecbuild].each do |dep|
      resource(dep).stage(deps/dep)
    end

    args = [
      "-DGRIB_BUILD_TESTS=OFF",
      "-DGRIB_BUILD_EXAMPLES=OFF",
      "-DGRIB_BUILD_BENCHMARKS=OFF",
      "-DGRIB_BUILD_FUZZERS=OFF",
      "-DGRIB_ENABLE_LTO=OFF",
      "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
      "-DFETCHCONTENT_SOURCE_DIR_GLAZE=#{deps}/glaze",
      "-DFETCHCONTENT_SOURCE_DIR_ECCODES=#{deps}/eccodes",
      "-DFETCHCONTENT_SOURCE_DIR_LIBAEC=#{deps}/libaec",
      "-DFETCHCONTENT_SOURCE_DIR_ECBUILD=#{deps}/ecbuild",
      "-DPython3_EXECUTABLE=#{Formula["python@3.13"].opt_bin}/python3.13",
    ]

    system "cmake", "-S", ".", "-B", "build", *args, *std_cmake_args
    system "cmake", "--build", "build"
    system "cmake", "--install", "build"
  end

  test do
    (testpath/"CMakeLists.txt").write <<~CMAKE
      cmake_minimum_required(VERSION 3.31)
      project(grib_brew_test LANGUAGES CXX)
      set(CMAKE_CXX_STANDARD 23)
      find_package(grib CONFIG REQUIRED)
      add_executable(test_app main.cpp)
      target_link_libraries(test_app PRIVATE grib::grib)
    CMAKE

    (testpath/"main.cpp").write <<~CPP
      #include <grib/grib.hpp>
      int main() {
          const grib::Result<std::vector<grib::GribIndexEntry>> parsed =
              grib::parse_nomads_idx("1:0:d=2026121400:TMP:2 m above ground:anl:\\n");
          const grib::Result<grib::GribHandle> empty = grib::GribHandle::from_bytes({});
          return parsed && parsed->size() == 1 && !empty.has_value() ? 0 : 1;
      }
    CPP

    args = ["-DCMAKE_PREFIX_PATH=#{prefix}"]
    # Homebrew's Linux test environment treats its lib directory as implicit.
    args << "-DCMAKE_BUILD_RPATH=#{HOMEBREW_PREFIX}/lib" if OS.linux?
    system "cmake", "-S", testpath, "-B", testpath/"build", *args
    system "cmake", "--build", testpath/"build"
    system testpath/"build/test_app"
  end
end
