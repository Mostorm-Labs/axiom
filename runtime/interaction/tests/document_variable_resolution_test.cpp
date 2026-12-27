#include "../src/document_variable_resolution.hpp"
#include "../../semantic/tests/fixtures/document_variables_cases.hpp"

#include <array>
#include <cassert>
#include <limits>

using namespace canvas::interaction::document_variables;
namespace fixture = canvas::semantic::test::document_variables;

int main() {
    const auto modes = fixture::expectedModes();
    for (const auto& mode : modes) {
        const auto check = [](const Value& authored, const Value& fallback,
                              const Value& active, const Value& local) {
            auto result = resolve({authored, fallback, active, {}});
            assert(result.error == Error::none && result.value == active && result.source == Source::mode);
            const std::array overrides{Override{1, local}};
            result = resolve({authored, fallback, active, overrides});
            assert(result.error == Error::none && result.value == local && result.source == Source::override_value);
            result = resolve({authored, fallback, {}, {}});
            assert(result.error == Error::none && result.value == fallback && result.source == Source::variable_default);
            result = resolve({authored, {}, {}, {}});
            assert(result.error == Error::none && result.value == authored && result.source == Source::authored);
        };
        check(fixture::light_color, fixture::light_color, mode.bound_color, mode.overridden_color);
        check(fixture::light_spacing, fixture::light_spacing, mode.bound_spacing, mode.overridden_spacing);
        check(fixture::lightText(), fixture::lightText(), mode.bound_text, mode.overridden_text);
    }
    const std::array nested{Override{1, 12.0}, Override{3, 18.0}, Override{2, 14.0}};
    auto result = resolve({8.0, 8.0, 16.0, nested});
    assert(result.error == Error::none && std::get<double>(*result.value) == 18.0);
    const std::array duplicate{Override{1, 12.0}, Override{3, 18.0}, Override{1, 14.0}};
    assert(resolve({8.0, 8.0, 16.0, duplicate}).error == Error::ambiguous_override);
    assert(resolve({8.0, {}, 16.0, {}}).error == Error::mode_without_binding);
    assert(resolve({8.0, fixture::light_color, {}, {}}).error == Error::type_mismatch);
    assert(resolve({8.0, -1.0, {}, {}}).error == Error::invalid_value);
    assert(resolve({8.0, 1000000.0, {}, {}}).error == Error::none);
    assert(resolve({8.0, 1000001.0, {}, {}}).error == Error::invalid_value);
    assert(resolve({8.0, std::numeric_limits<double>::quiet_NaN(), {}, {}}).error == Error::invalid_value);
    auto badColor = fixture::light_color; badColor.a = 1.5F;
    assert(resolve({fixture::light_color, badColor, {}, {}}).error == Error::invalid_value);
    auto badText = fixture::lightText(); badText.font_resource_id.reset();
    assert(resolve({fixture::lightText(), badText, {}, {}}).error == Error::invalid_value);
    badText = fixture::lightText(); badText.weight = 350;
    assert(resolve({fixture::lightText(), badText, {}, {}}).error == Error::invalid_value);
}
