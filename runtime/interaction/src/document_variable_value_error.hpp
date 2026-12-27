#pragma once
namespace canvas::interaction::document_variables {
enum class ObjectValueError { none, invalid_target, invalid_mode, invalid_binding,
                              invalid_value, unsupported_instance, invalid_anchor,
                              font_not_ready, overlapping_range };
}
