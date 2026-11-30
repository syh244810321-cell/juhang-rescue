#include "../include/bounded_http_io.h"
#include <iostream>
#include <string>
#include <vector>
#include <stdexcept>
#include <cstring>

static uint32_t ticks;
static uint32_t now() { return ticks; }
static void wait(uint32_t ms) { ticks += ms; }
struct FakeClient {
  std::string input, output;
  size_t offset = 0;
  uint32_t start = 0, firstDelay = 0, perByte = 0;
  bool keepAlive = true, stuckWrite = false, exaggeratedRead = false;
  int negativeReads = 0;
  size_t writeLimit = 2;
  explicit FakeClient(std::string data = "") : input(data), start(ticks) {}
  int available() {
    if (offset >= input.size()) return 0;
    return static_cast<uint32_t>(ticks - start) >= firstDelay + offset * perByte ? 1 : 0;
  }
  bool connected() { return keepAlive || offset < input.size(); }
  int read(uint8_t* destination, size_t capacity) {
    if (negativeReads) { --negativeReads; return -1; }
    if (!available() || !capacity) return -1;
    if (exaggeratedRead) return static_cast<int>(capacity + 1);
    destination[0] = static_cast<uint8_t>(input[offset++]);
    return 1;
  }
  size_t write(const uint8_t* data, size_t capacity) {
    if (stuckWrite) return 0;
    const size_t n = std::min(writeLimit, capacity);
    output.append(reinterpret_cast<const char*>(data), n);
    return n;
  }
};
static void check(bool value) { if (!value) throw std::runtime_error("assertion failed"); }
static bool readResponse(FakeClient& client, bounded_http::Budget& budget, std::string& output, size_t max = 8192) {
  bounded_http::Headers headers;
  return bounded_http::readHeaders(client, headers, budget) &&
      bounded_http::readBody(client, headers, budget, max,
        [&](const uint8_t* data, size_t n) { output.append(reinterpret_cast<const char*>(data), n); return true; });
}
int main() {
  unsigned passed = 0;
  auto test = [&](const char* name, auto action) {
    ticks = 0;
    try { action(); ++passed; std::cout << "PASS " << name << '\n'; }
    catch (...) { std::cerr << "FAIL " << name << '\n'; std::exit(1); }
  };
  test("fragmented headers and body", [] {
    FakeClient c("HTTP/1.1 200 OK\r\ncontent-length: 5\r\n\r\nhello"); c.perByte = 3;
    bounded_http::Budget b(now,wait,1000,20); std::string result;
    check(readResponse(c,b,result) && result == "hello");
  });
  test("split WAV header waits for later packets", [] {
    FakeClient c("RIFF" + std::string(40,'x')); c.firstDelay = 30; c.perByte = 2;
    bounded_http::Budget b(now,wait,500,100); uint8_t out[44]{};
    check(bounded_http::readExact(c,out,sizeof(out),b) && !memcmp(out,"RIFF",4));
  });
  test("negative TLS read is not an unsigned length", [] {
    FakeClient c("abc"); c.negativeReads = 4;
    bounded_http::Budget b(now,wait,200,50); uint8_t out[5]{7,7,7,7,7};
    check(bounded_http::readExact(c,out+1,3,b) && out[0] == 7 && out[4] == 7 && !memcmp(out+1,"abc",3));
  });
  test("permanent negative read has bounded exit", [] {
    FakeClient c("abc"); c.negativeReads = 100000;
    bounded_http::Budget b(now,wait,200,40); uint8_t out[3]{};
    check(!bounded_http::readExact(c,out,3,b) && ticks <= 42);
  });
  test("content length stops before persistent connection closes", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK");
    bounded_http::Budget b(now,wait,1000,100); std::string result;
    check(readResponse(c,b,result) && result == "OK" && ticks == 0);
  });
  test("chunked response decodes split JSON and trailers", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3;foo=bar\r\nabc\r\n2\r\nde\r\n0\r\nX-Test: done\r\n\r\n"); c.perByte=1;
    bounded_http::Budget b(now,wait,1000,30); std::string result;
    check(readResponse(c,b,result) && result == "abcde");
  });
  test("upstream silence does not hang", [] {
    FakeClient c; bounded_http::Budget b(now,wait,200,40); std::string result;
    check(!readResponse(c,b,result) && ticks <= 42);
  });
  test("slow trickle cannot reset whole-turn deadline", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK"); c.perByte = 10;
    bounded_http::Budget b(now,wait,100,40); std::string result;
    check(!readResponse(c,b,result) && ticks <= 102);
  });
  test("partial upload writes are completed", [] {
    FakeClient c; bounded_http::Budget b(now,wait,200,40); const std::string data="partial writes";
    check(bounded_http::writeAll(c,reinterpret_cast<const uint8_t*>(data.data()),data.size(),b) && c.output==data);
  });
  test("stalled upload terminates", [] {
    FakeClient c; c.stuckWrite=true; bounded_http::Budget b(now,wait,200,40); uint8_t byte=1;
    check(!bounded_http::writeAll(c,&byte,1,b) && ticks<=42);
  });
  test("oversized response rejected", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 9000\r\n\r\n");
    bounded_http::Budget b(now,wait,200,40); std::string result;
    check(!readResponse(c,b,result) && result.empty());
  });
  test("conflicting response lengths rejected", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nabc");
    bounded_http::Budget b(now,wait,200,40); std::string result; check(!readResponse(c,b,result));
  });
  test("ambiguous chunked and length framing rejected", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nTransfer-Encoding: chunked\r\n\r\n");
    bounded_http::Budget b(now,wait,200,40); std::string result; check(!readResponse(c,b,result));
  });
  test("truncated body rejected on disconnect", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nab"); c.keepAlive=false;
    bounded_http::Budget b(now,wait,200,40); std::string result; check(!readResponse(c,b,result));
  });
  test("truncated chunk rejected", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nab"); c.keepAlive=false;
    bounded_http::Budget b(now,wait,200,40); std::string result; check(!readResponse(c,b,result));
  });
  test("oversized chunk rejected", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffffffffff\r\n");
    bounded_http::Budget b(now,wait,200,40); std::string result; check(!readResponse(c,b,result));
  });
  test("wearer interruption cancels waiting", [] {
    FakeClient c; bool cancelled=false;
    bounded_http::Budget b(now,wait,2000,1000,[](void* p) { if(ticks>=30) {*static_cast<bool*>(p)=true;return false;}return true; },&cancelled);
    uint8_t byte; check(!bounded_http::readExact(c,&byte,1,b) && cancelled && b.cancelled && ticks<=32);
  });
  test("deadline survives millis rollover", [] {
    ticks=0xfffffff0; FakeClient c; bounded_http::Budget b(now,wait,40,100);
    uint8_t byte; check(!bounded_http::readExact(c,&byte,1,b) && static_cast<uint32_t>(ticks-b.started)<=42);
  });
  test("impossible socket count cannot overrun buffer", [] {
    FakeClient c("x");c.exaggeratedRead=true;bounded_http::Budget b(now,wait,200,40);
    uint8_t out[2]{};check(!bounded_http::readExact(c,out,sizeof(out),b));
  });
  test("one-byte PCM fragments remain aligned", [] {
    FakeClient c(std::string("\x01\x02\x03\x04",4));c.perByte=5;
    bounded_http::Budget b(now,wait,200,40);uint8_t out[4]{};
    check(bounded_http::readExact(c,out,sizeof(out),b) && out[0]==1 && out[3]==4);
  });
  test("invalid header line cannot grow unbounded", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nX-Test: "+std::string(600,'x')+"\r\n\r\n");
    bounded_http::Budget b(now,wait,200,40);std::string result;check(!readResponse(c,b,result));
  });
  test("shared deadline includes upload and response", [] {
    FakeClient c("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK");c.firstDelay=80;
    bounded_http::Budget b(now,wait,100,90);ticks=90;c.perByte=2;std::string result;
    check(!readResponse(c,b,result) && ticks<=102);
  });
  std::cout << passed << " voice I/O regression tests passed\n";
}
