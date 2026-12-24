#pragma once

#include <cstddef>

/// @brief Escapes a string for use as an InfluxDB line-protocol tag value.
/// @details Newline and carriage return characters are not allowed in tag values
/// and will cause the function to return `false`.
/// @param input The input string to escape.
/// @param output The output buffer where the escaped string will be stored.
/// @param outputSize The size of the output buffer.
/// @return `true` if the string was successfully escaped;
/// `false` if the input was invalid or the output buffer was too small.
bool escapeInfluxTagValue(const char *input, char *output, size_t outputSize);

/// @brief Escapes a string for safe inclusion inside a JSON string literal.
void escapeJsonString(const char *input, char *output, size_t outputSize);

/// @brief Builds a valid lowercase DNS/mDNS hostname from a prefix and room name.
void buildHostname(const char *prefix, const char *roomName, char *output, size_t outputSize);
