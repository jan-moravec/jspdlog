// Target 7: string_of from jspdlog/testing.h, with any text as the value of a key. It must agree with the independent
// decoder of fuzz_support.h, decoding what that decoder accepts and throwing for the rest, and with a JSON parser on
// every string the parser accepts.
#include <jspdlog/testing.h>

#include "fuzz_support.h"

#include <stdexcept>

// NOLINTNEXTLINE(readability-identifier-naming): libFuzzer requires this name
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size)
{
    const std::string line = "{\"k\":" + std::string(fuzz::as_text(data, size)) + "}";

    std::optional<std::string> decoded;
    bool threw = false;
    try
    {
        decoded = jspdlog::testing::string_of(line, "k");
    }
    catch (const std::invalid_argument &)
    {
        threw = true;
    }

    std::optional<std::string> raw;
    try
    {
        raw = jspdlog::testing::value_of(line, "k");
    }
    catch (const std::invalid_argument &)
    {
        FUZZ_CHECK(threw); // not an object that the readers take
        return 0;
    }
    if (!raw)
    {
        fuzz::fail("raw.has_value()", __FILE__, __LINE__); // k is the first key of an object
    }

    const std::optional<std::string> expected = fuzz::decode_json_string(*raw);
    FUZZ_CHECK(threw == !expected.has_value());
    FUZZ_CHECK(decoded == expected);

    // The parser rejects text that is not UTF-8, which string_of copies, so it checks only the strings it accepts. It
    // also skips a byte order mark, which is not part of a value, so only text that starts with a quote is compared.
    const nlohmann::json parsed = nlohmann::json::parse(*raw, nullptr, false);
    if (raw->front() == '"' && parsed.is_string())
    {
        FUZZ_CHECK(decoded == parsed.get<std::string>());
    }
    return 0;
}
