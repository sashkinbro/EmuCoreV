// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

// SceHttp client protocol pieces (http/protocol.h) and the package promoter plan (packages/promote.h).

#include <http/protocol.h>

#include <modules/background_download.h>

#define ECV_PROMOTE_PLAN_ONLY
#include <packages/promote.h>

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

using namespace ecv::http;

TEST(HttpProtocol, ParsesAbsoluteUrls) {
    auto url = parse_url("HTTP://Zeus.DL.playstation.net/cdn/UP0001/PCSE00001_00/file.pkg?x=1#frag");
    ASSERT_TRUE(url);
    EXPECT_EQ(url->scheme, "http");
    EXPECT_EQ(url->host, "zeus.dl.playstation.net");
    EXPECT_EQ(url->port, 80);
    EXPECT_EQ(url->target, "/cdn/UP0001/PCSE00001_00/file.pkg?x=1");
    EXPECT_EQ(url->host_header(), "zeus.dl.playstation.net");

    url = parse_url("https://nopaystation.com");
    ASSERT_TRUE(url);
    EXPECT_TRUE(url->secure());
    EXPECT_EQ(url->port, 443);
    EXPECT_EQ(url->target, "/");

    url = parse_url("https://user:pw@[::1]:8443?q");
    ASSERT_TRUE(url);
    EXPECT_EQ(url->host, "::1");
    EXPECT_EQ(url->port, 8443);
    EXPECT_EQ(url->userinfo, "user:pw");
    EXPECT_EQ(url->target, "/?q");
    EXPECT_EQ(url->host_header(), "[::1]:8443");

    EXPECT_FALSE(parse_url("ftp://example.com/"));
    EXPECT_FALSE(parse_url("http:///nohost"));
    EXPECT_FALSE(parse_url("http://example.com:0/"));
    EXPECT_FALSE(parse_url("http://example.com:70000/"));
    EXPECT_FALSE(parse_url("http://example.com/a b"));
    EXPECT_FALSE(parse_url("example.com/path"));
}

TEST(HttpProtocol, ResolvesRedirectLocations) {
    const auto base = *parse_url("http://a.example/dir/sub/file.tsv?q=1");
    EXPECT_EQ(resolve_reference(base, "https://b.example/x")->str(), "https://b.example/x");
    EXPECT_EQ(resolve_reference(base, "//c.example/y")->str(), "http://c.example/y");
    EXPECT_EQ(resolve_reference(base, "/root")->str(), "http://a.example/root");
    EXPECT_EQ(resolve_reference(base, "other")->str(), "http://a.example/dir/sub/other");
    EXPECT_EQ(resolve_reference(base, "../up?z")->str(), "http://a.example/dir/up?z");
    EXPECT_EQ(resolve_reference(base, "./same/")->str(), "http://a.example/dir/sub/same/");
    EXPECT_EQ(resolve_reference(base, "?only")->str(), "http://a.example/dir/sub/file.tsv?only");
    EXPECT_EQ(resolve_reference(base, "../../../../top")->str(), "http://a.example/top");
    EXPECT_FALSE(resolve_reference(base, ""));
}

TEST(HttpProtocol, BuildsRequestHeads) {
    const HeaderList headers = { { "Host", "a.example" }, { "Range", "bytes=10-" } };
    EXPECT_EQ(build_request_head("GET", "/f.pkg", false, headers), "GET /f.pkg HTTP/1.1\r\nHost: a.example\r\nRange: bytes=10-\r\n\r\n");
    EXPECT_EQ(build_request_head("HEAD", "/", true, {}), "HEAD / HTTP/1.0\r\n\r\n");
}

TEST(HttpProtocol, ParsesResponseHeads) {
    const std::string raw = "HTTP/1.1 206 Partial Content\r\nContent-Length: 90\r\nContent-Range: bytes 10-99/100\r\nX-Folded: a\r\n b\r\n\r\nBODY";
    const size_t length = head_length(raw);
    ASSERT_EQ(length, raw.size() - 4);
    ResponseHead head;
    ASSERT_TRUE(parse_response_head(std::string_view(raw).substr(0, length), head));
    EXPECT_EQ(head.status, 206);
    EXPECT_EQ(head.reason, "Partial Content");
    EXPECT_EQ(head.minor, 1);
    EXPECT_EQ(*find_header(head.headers, "content-length"), "90");
    EXPECT_EQ(*find_header(head.headers, "X-Folded"), "a b");
    EXPECT_EQ(serialize_head(head).substr(0, 30), "HTTP/1.1 206 Partial Content\r\n");

    // bare LF and an empty reason
    ResponseHead lf;
    const std::string lf_raw = "HTTP/1.0 200\nA: 1\n\n";
    EXPECT_EQ(head_length(lf_raw), lf_raw.size());
    ASSERT_TRUE(parse_response_head(lf_raw, lf));
    EXPECT_EQ(lf.status, 200);
    EXPECT_EQ(lf.minor, 0);

    EXPECT_EQ(head_length("HTTP/1.1 200 OK\r\nA: 1\r\n"), 0u);
    ResponseHead bad;
    EXPECT_FALSE(parse_response_head("ICY 200 OK\r\n\r\n", bad));
    EXPECT_FALSE(parse_response_head("HTTP/1.1 2000 OK\r\n\r\n", bad));
    EXPECT_FALSE(parse_response_head("HTTP/1.1 200 OK\r\nnocolon\r\n\r\n", bad));
}

TEST(HttpProtocol, ChoosesBodyFraming) {
    ResponseHead head;
    head.status = 200;
    head.headers = { { "Content-Length", "123" } };
    EXPECT_EQ(body_framing(false, head).kind, Framing::Length);
    EXPECT_EQ(body_framing(false, head).length, 123u);
    EXPECT_EQ(body_framing(true, head).kind, Framing::None);

    head.headers = { { "Transfer-Encoding", "gzip, Chunked" }, { "Content-Length", "5" } };
    EXPECT_EQ(body_framing(false, head).kind, Framing::Chunked);

    head.headers = {};
    EXPECT_EQ(body_framing(false, head).kind, Framing::UntilClose);

    head.headers = { { "Content-Length", "5" }, { "Content-Length", "6" } };
    EXPECT_FALSE(body_framing(false, head).valid);

    head.status = 204;
    head.headers = { { "Content-Length", "5" } };
    EXPECT_EQ(body_framing(false, head).kind, Framing::None);
    head.status = 304;
    EXPECT_EQ(body_framing(false, head).kind, Framing::None);
}

static std::string decode_all(const std::string &encoded, size_t in_step, size_t out_step, bool &done, bool &error) {
    ChunkedDecoder decoder;
    std::string out;
    std::vector<uint8_t> buffer(out_step);
    size_t pos = 0;
    while (pos < encoded.size() && !decoder.done() && !decoder.error()) {
        const size_t n = std::min(in_step, encoded.size() - pos);
        size_t produced = 0;
        const size_t consumed = decoder.feed(reinterpret_cast<const uint8_t *>(encoded.data() + pos), n, buffer.data(), buffer.size(), produced);
        out.append(reinterpret_cast<const char *>(buffer.data()), produced);
        pos += consumed;
        if (consumed == 0 && produced == 0)
            break;
    }
    done = decoder.done();
    error = decoder.error();
    return out;
}

TEST(HttpProtocol, DecodesChunkedBodiesInAnySlicing) {
    const std::string encoded = "4;ext=1\r\nWiki\r\n5\r\npedia\r\nE\r\n in\r\n\r\nchunks.\r\n0\r\nTrailer: x\r\n\r\n";
    for (size_t in_step : { 1u, 2u, 3u, 7u, 1000u }) {
        for (size_t out_step : { 1u, 4u, 64u }) {
            bool done = false, error = false;
            EXPECT_EQ(decode_all(encoded, in_step, out_step, done, error), "Wikipedia in\r\n\r\nchunks.") << in_step << "/" << out_step;
            EXPECT_TRUE(done);
            EXPECT_FALSE(error);
        }
    }
    bool done = false, error = false;
    decode_all("zz\r\n", 10, 10, done, error);
    EXPECT_TRUE(error);
    decode_all("3\r\nabcX", 10, 10, done, error);
    EXPECT_TRUE(error);
}

TEST(HttpProtocol, RedirectRules) {
    EXPECT_TRUE(is_redirect(301));
    EXPECT_TRUE(is_redirect(308));
    EXPECT_FALSE(is_redirect(304));
    EXPECT_FALSE(is_redirect(300));
    EXPECT_EQ(redirect_method(303, "POST"), "GET");
    EXPECT_EQ(redirect_method(303, "HEAD"), "HEAD");
    EXPECT_EQ(redirect_method(302, "POST"), "GET");
    EXPECT_EQ(redirect_method(302, "GET"), "GET");
    EXPECT_EQ(redirect_method(307, "POST"), "POST");
}

TEST(HttpProtocol, ParsesRanges) {
    const auto range = parse_content_range("bytes 100-199/1000");
    ASSERT_TRUE(range);
    EXPECT_EQ(range->first, 100u);
    EXPECT_EQ(range->last, 199u);
    EXPECT_EQ(*range->total, 1000u);
    EXPECT_FALSE(parse_content_range("bytes 100-99/1000"));
    EXPECT_FALSE(parse_content_range("bytes 0-999/999"));
    EXPECT_FALSE(parse_content_range("items 0-1/2"));
    EXPECT_FALSE(parse_content_range("bytes 0-1/*")->total);
    EXPECT_EQ(*parse_open_range_start("bytes=4096-"), 4096u);
    EXPECT_FALSE(parse_open_range_start("bytes=0-10"));
}

TEST(HttpProtocol, HandsOffOnlyLargeFileDownloads) {
    ResponseHead head;
    head.status = 200;
    head.headers = { { "Content-Type", "application/octet-stream" }, { "Content-Length", std::to_string(200u << 20) } };
    EXPECT_TRUE(should_hand_off("GET", head, body_framing(false, head)));
    EXPECT_FALSE(should_hand_off("POST", head, body_framing(false, head)));

    // a resumed package: 206 for the tail of a large resource, whatever the tail's own length
    head.status = 206;
    head.headers = { { "Content-Length", "1000" }, { "Content-Range", "bytes 209714200-209715199/209715200" } };
    EXPECT_TRUE(should_hand_off("GET", head, body_framing(false, head)));

    // lists and pages stream through the guest's socket
    head.status = 200;
    head.headers = { { "Content-Type", "text/tab-separated-values; charset=utf-8" }, { "Content-Length", std::to_string(5u << 20) } };
    EXPECT_FALSE(should_hand_off("GET", head, body_framing(false, head)));
    head.headers = { { "Content-Type", "application/vnd.api+json" }, { "Content-Length", std::to_string(5u << 20) } };
    EXPECT_FALSE(should_hand_off("GET", head, body_framing(false, head)));
    head.headers = { { "Content-Length", "1000" } };
    EXPECT_FALSE(should_hand_off("GET", head, body_framing(false, head)));
    head.headers = { { "Transfer-Encoding", "chunked" } };
    EXPECT_FALSE(should_hand_off("GET", head, body_framing(false, head)));
    head.headers = { { "Content-Encoding", "gzip" }, { "Content-Length", std::to_string(5u << 20) } };
    EXPECT_FALSE(should_hand_off("GET", head, body_framing(false, head)));
    head.status = 404;
    head.headers = { { "Content-Length", std::to_string(5u << 20) } };
    EXPECT_FALSE(should_hand_off("GET", head, body_framing(false, head)));
}

static void put_be32(std::vector<uint8_t> &b, size_t at, uint32_t v) {
    b[at] = uint8_t(v >> 24);
    b[at + 1] = uint8_t(v >> 16);
    b[at + 2] = uint8_t(v >> 8);
    b[at + 3] = uint8_t(v);
}

static void put_le32(std::vector<uint8_t> &b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++)
        b[at + i] = uint8_t(v >> (8 * i));
}

TEST(HttpProtocol, NamesPackagesFromTheirHeader) {
    std::vector<uint8_t> pkg(0x2000, 0);
    put_be32(pkg, 0, 0x7F504B47);
    const char cid[] = "EP4497-PCSB00074_00-0000000000000000";
    std::memcpy(pkg.data() + 0x30, cid, sizeof(cid) - 1);
    put_be32(pkg, 8, 0x100); // info offset
    put_be32(pkg, 12, 2); // info count
    put_be32(pkg, 0x100, 2); // content type record
    put_be32(pkg, 0x104, 4);
    put_be32(pkg, 0x108, 0x15);
    put_be32(pkg, 0x10C, 14); // sfo record
    put_be32(pkg, 0x110, 8);
    put_be32(pkg, 0x114, 0x1000);
    put_be32(pkg, 0x118, 0x100);
    // param.sfo with TITLE and TITLE_ID
    const size_t sfo = 0x1000;
    put_le32(pkg, sfo, 0x46535000);
    put_le32(pkg, sfo + 8, 20 + 2 * 16); // key table
    put_le32(pkg, sfo + 12, 20 + 2 * 16 + 16); // data table
    put_le32(pkg, sfo + 16, 2);
    const size_t keys = sfo + 52;
    std::memcpy(pkg.data() + keys, "TITLE\0TITLE_ID\0", 15);
    const size_t data = sfo + 68;
    std::memcpy(pkg.data() + data, "Demo Game\0", 10);
    std::memcpy(pkg.data() + data + 16, "PCSB00074\0", 10);
    // entry 0: TITLE
    pkg[sfo + 20] = 0;
    pkg[sfo + 22] = 0x04;
    pkg[sfo + 23] = 0x02;
    put_le32(pkg, sfo + 24, 10);
    put_le32(pkg, sfo + 32, 0);
    // entry 1: TITLE_ID
    pkg[sfo + 36] = 6;
    pkg[sfo + 38] = 0x04;
    pkg[sfo + 39] = 0x02;
    put_le32(pkg, sfo + 40, 10);
    put_le32(pkg, sfo + 48, 16);

    const auto label = describe_package(pkg.data(), pkg.size());
    ASSERT_TRUE(label);
    EXPECT_EQ(label->content_id, cid);
    EXPECT_EQ(label->title_id, "PCSB00074");
    EXPECT_EQ(label->title, "Demo Game");

    // only the header arrived so far: still named by its content id
    const auto partial = describe_package(pkg.data(), 0x200);
    ASSERT_TRUE(partial);
    EXPECT_EQ(partial->title_id, "PCSB00074");
    EXPECT_TRUE(partial->title.empty());

    pkg[0] = 0;
    EXPECT_FALSE(describe_package(pkg.data(), pkg.size()));
}

TEST(PromoterPlan, PlacesApplicationsPatchesAndAddOns) {
    auto p = promote::plan("gd", "PCSE00001", "UP0001-PCSE00001_00-0000000000000000", true, false);
    EXPECT_EQ(p.error, 0u);
    EXPECT_EQ(p.kind, promote::Kind::Application);
    EXPECT_TRUE(p.license_from_folder);

    // NoNpDrm content without its license cannot be decrypted
    EXPECT_EQ(promote::plan("gd", "PCSE00001", "UP0001-PCSE00001_00-0000000000000000", false, false).error, static_cast<uint32_t>(promote::ERROR_LICENSE));

    p = promote::plan("gp", "PCSE00001", "UP0001-PCSE00001_00-0000000000000000", false, true);
    EXPECT_EQ(p.error, 0u);
    EXPECT_EQ(p.kind, promote::Kind::Patch);
    EXPECT_FALSE(p.license_from_folder);
    EXPECT_EQ(promote::plan("gp", "PCSE00001", "UP0001-PCSE00001_00-0000000000000000", false, false).error, static_cast<uint32_t>(promote::ERROR_NOT_INSTALLED));

    p = promote::plan("ac", "PCSE00001", "UP0001-PCSE00001_00-DLCPACK000000001", true, true);
    EXPECT_EQ(p.error, 0u);
    EXPECT_EQ(p.kind, promote::Kind::AddOn);
    EXPECT_EQ(p.addon_dir, "DLCPACK000000001");
    EXPECT_EQ(promote::plan("ac", "PCSE00001", "SHORT", true, true).error, static_cast<uint32_t>(promote::ERROR_INVALID_PACKAGE));

    EXPECT_EQ(promote::plan("gd", "../evil", "x", true, false).error, static_cast<uint32_t>(promote::ERROR_INVALID_PACKAGE));
    EXPECT_EQ(promote::plan("gd", "", "x", true, false).error, static_cast<uint32_t>(promote::ERROR_INVALID_PACKAGE));
}

TEST(BackgroundDownload, OnlyPsVitaPackagesAreQueued) {
    EXPECT_TRUE(bgdl::is_vita_content_type(0x15)); // application
    EXPECT_TRUE(bgdl::is_vita_content_type(0x16)); // add-on
    EXPECT_TRUE(bgdl::is_vita_content_type(0x1F)); // theme
    for (uint32_t other : { 0x06u, 0x07u, 0x0Eu, 0x0Fu, 0x10u, 0x18u, 0x1Du, 0u })
        EXPECT_FALSE(bgdl::is_vita_content_type(other)) << other;
}
