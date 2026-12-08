// Own JSON reader/writer (io/json.h).

#include <string>

#include "io/json.h"
#include "lmbtest.h"

using lmb::detail::Json;

TEST_CASE("json: parse, look up, write and read back") {
    const std::string text = R"({"version": 1, "name": "Gr\u00f6\u00dfe \"x\"", "ok": true, "none": null,
        "size": [1920, 1080], "time": 12.345678901234567, "neg": -0.5e-3,
        "emoji": "\ud83d\ude00", "nested": {"a": [], "b": {}}})";
    Json j;
    std::string error;
    REQUIRE(Json::parse(text, j, error));
    CHECK_EQ(j["version"].toInt(), 1);
    CHECK(j["name"].toString() == "Größe \"x\"");
    CHECK(j["ok"].toBool());
    CHECK(j["none"].isNull());
    CHECK(j.has("none") && !j.has("missing") && j["missing"].isNull());
    CHECK_EQ(j["size"].size(), 2u);
    CHECK_EQ(j["size"][1].toInt(), 1080);
    CHECK(j["size"][5].isNull());
    CHECK_EQ(j["time"].toNumber(), 12.345678901234567);
    CHECK_EQ(j["neg"].toNumber(), -0.0005);
    CHECK(j["emoji"].toString() == "\xf0\x9f\x98\x80");
    CHECK(j["nested"]["a"].isArray() && j["nested"]["b"].isObject());
    CHECK_EQ(j["name"].toInt(7), 7); // wrong type: the fallback
    // write and read back: the same values, key order kept
    for (int indent : {0, 2}) {
        Json back;
        REQUIRE(Json::parse(j.dump(indent), back, error));
        CHECK(back.dump(0) == j.dump(0));
        CHECK(back.members().front().first == "version");
    }
    CHECK(Json(3.0).dump(0) == "3");
    CHECK(Json(0.1).dump(0) == "0.1");
    CHECK(Json(std::int64_t(9007199254740991)).dump(0) == "9007199254740991");
    CHECK(Json(std::string("a\nb\x01")).dump(0) == "\"a\\nb\\u0001\"");
}

TEST_CASE("json: building values; set replaces") {
    Json o = Json::object();
    o.set("a", 1);
    o.set("b", "x");
    o.set("a", 2);
    Json& list = o.set("list", Json::array());
    list.push(true);
    list.push(Json());
    CHECK(o.dump(0) == R"({"a":2,"b":"x","list":[true,null]})");
}

TEST_CASE("json: syntax errors fail with a position") {
    std::string error;
    Json j;
    for (const char* bad : {"", "{", "[1,]", "{\"a\" 1}", "{'a': 1}", "01", "1.", "-", "\"abc", "\"\\x\"", "tru",
                            "[1] x", "\"\\ud800\"", "\"a\tb\"", "1e999", "{\"a\":1,}"}) {
        error.clear();
        CHECK(!Json::parse(bad, j, error));
        CHECK(!error.empty());
    }
    std::string deep(600, '[');
    deep += std::string(600, ']');
    CHECK(!Json::parse(deep, j, error));
    CHECK(Json::parse("\xef\xbb\xbf {\"a\": 1} ", j, error)); // BOM and spaces
}
