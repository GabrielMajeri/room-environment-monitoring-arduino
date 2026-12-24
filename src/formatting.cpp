#include "formatting.hpp"

#include <cctype>

bool escapeInfluxTagValue(const char *input, char *output, size_t outputSize)
{
  if (input == nullptr || output == nullptr || outputSize == 0)
  {
    return false;
  }

  size_t outputLength = 0;
  for (const char *character = input; *character != '\0'; ++character)
  {
    if (*character == '\n' || *character == '\r')
    {
      return false;
    }

    const bool needsEscape =
        *character == ' ' || *character == ',' || *character == '=' || *character == '\\';
    const size_t requiredLength = needsEscape ? 2 : 1;
    if (outputLength + requiredLength >= outputSize)
    {
      return false;
    }

    if (needsEscape)
    {
      output[outputLength++] = '\\';
    }
    output[outputLength++] = *character;
  }

  output[outputLength] = '\0';
  return true;
}

void escapeJsonString(const char *input, char *output, size_t outputSize)
{
  if (output == nullptr || outputSize == 0)
  {
    return;
  }

  size_t length = 0;
  auto appendChar = [&](char c)
  {
    if (length + 1 < outputSize)
    {
      output[length++] = c;
    }
  };

  for (const char *p = input; p != nullptr && *p != '\0'; ++p)
  {
    const unsigned char uc = static_cast<unsigned char>(*p);
    switch (uc)
    {
    case '"':
      appendChar('\\');
      appendChar('"');
      break;
    case '\\':
      appendChar('\\');
      appendChar('\\');
      break;
    case '\b':
      appendChar('\\');
      appendChar('b');
      break;
    case '\f':
      appendChar('\\');
      appendChar('f');
      break;
    case '\n':
      appendChar('\\');
      appendChar('n');
      break;
    case '\r':
      appendChar('\\');
      appendChar('r');
      break;
    case '\t':
      appendChar('\\');
      appendChar('t');
      break;
    default:
      if (uc >= 0x20)
      {
        appendChar(static_cast<char>(uc));
      }
      break;
    }
  }

  output[length] = '\0';
}

void buildHostname(const char *prefix, const char *roomName, char *output, size_t outputSize)
{
  if (output == nullptr || outputSize == 0)
  {
    return;
  }

  size_t length = 0;
  auto appendChar = [&](char c)
  {
    if (length + 1 < outputSize)
    {
      output[length++] = c;
    }
  };

  for (const char *p = prefix; p != nullptr && *p != '\0'; ++p)
  {
    appendChar(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
  }

  if (roomName != nullptr && *roomName != '\0')
  {
    if (length > 0 && output[length - 1] != '-')
    {
      appendChar('-');
    }

    for (const char *p = roomName; *p != '\0'; ++p)
    {
      const unsigned char uc = static_cast<unsigned char>(*p);
      if (std::isalnum(uc))
      {
        appendChar(static_cast<char>(std::tolower(uc)));
      }
      else if (length > 0 && output[length - 1] != '-')
      {
        appendChar('-');
      }
    }
  }

  while (length > 0 && output[length - 1] == '-')
  {
    --length;
  }

  output[length] = '\0';
}
