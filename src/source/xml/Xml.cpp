#include <coral/source/xml/Xml.h>

#include <cctype>
#include <cstdint>
#include <limits>

namespace coral {
namespace {

bool isSpace(const char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view trimView(std::string_view text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && isSpace(text[begin])) {
    ++begin;
  }
  while (end > begin && isSpace(text[end - 1])) {
    --end;
  }
  return text.substr(begin, end - begin);
}

void appendUtf8(std::string& out, const uint32_t codePoint) {
  if (codePoint <= 0x7F) {
    out.push_back(static_cast<char>(codePoint));
  } else if (codePoint <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
    out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
  } else if (codePoint <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
    out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
  } else if (codePoint <= 0x10FFFF) {
    out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
    out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
  }
}

bool parseCodePoint(std::string_view value, uint32_t& codePoint) {
  if (value.empty()) {
    return false;
  }
  int base = 10;
  size_t offset = 0;
  if (value.size() > 1 && value[0] == 'x') {
    base = 16;
    offset = 1;
  }
  uint64_t parsed = 0;
  for (size_t i = offset; i < value.size(); ++i) {
    const char c = value[i];
    int digit = -1;
    if (c >= '0' && c <= '9') {
      digit = c - '0';
    } else if (base == 16 && c >= 'a' && c <= 'f') {
      digit = c - 'a' + 10;
    } else if (base == 16 && c >= 'A' && c <= 'F') {
      digit = c - 'A' + 10;
    }
    if (digit < 0) {
      return false;
    }
    parsed = parsed * static_cast<uint64_t>(base) + static_cast<uint64_t>(digit);
    if (parsed > 0x10FFFF) {
      return false;
    }
  }
  codePoint = static_cast<uint32_t>(parsed);
  return true;
}

} // namespace

bool XmlNode::hasAttribute(const std::string_view attributeName) const {
  for (const auto& attribute : attributes) {
    if (attribute.first == attributeName) {
      return true;
    }
  }
  return false;
}

std::string XmlNode::attribute(const std::string_view attributeName) const {
  for (const auto& attribute : attributes) {
    if (attribute.first == attributeName) {
      return attribute.second;
    }
  }
  return {};
}

const XmlNode* XmlNode::firstChild(const std::string_view childName) const {
  for (const auto& child : children) {
    if (child.name == childName) {
      return &child;
    }
  }
  return nullptr;
}

std::vector<const XmlNode*> XmlNode::childrenNamed(const std::string_view childName) const {
  std::vector<const XmlNode*> result;
  for (const auto& child : children) {
    if (child.name == childName) {
      result.push_back(&child);
    }
  }
  return result;
}

std::string XmlParser::decodeEntities(const std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '&') {
      result.push_back(text[i]);
      continue;
    }
    const size_t semicolon = text.find(';', i + 1);
    if (semicolon == std::string_view::npos) {
      result.push_back('&');
      continue;
    }
    const std::string_view entity = text.substr(i + 1, semicolon - i - 1);
    if (entity == "amp") {
      result.push_back('&');
    } else if (entity == "lt") {
      result.push_back('<');
    } else if (entity == "gt") {
      result.push_back('>');
    } else if (entity == "quot") {
      result.push_back('"');
    } else if (entity == "apos") {
      result.push_back('\'');
    } else if (!entity.empty() && entity[0] == '#') {
      uint32_t codePoint = 0;
      if (parseCodePoint(entity.substr(1), codePoint)) {
        appendUtf8(result, codePoint);
      } else {
        result.append(text.substr(i, semicolon - i + 1));
      }
    } else {
      result.append(text.substr(i, semicolon - i + 1));
    }
    i = semicolon;
  }
  return result;
}

std::optional<XmlNode> XmlParser::parse(const std::string_view document) {
  size_t position = 0;
  if (document.size() >= 3 && static_cast<uint8_t>(document[0]) == 0xEF &&
      static_cast<uint8_t>(document[1]) == 0xBB && static_cast<uint8_t>(document[2]) == 0xBF) {
    position = 3;
  }

  std::optional<XmlNode> root;
  std::vector<XmlNode*> stack;
  while (position < document.size()) {
    if (document[position] != '<') {
      const size_t next = document.find('<', position);
      const size_t end = next == std::string_view::npos ? document.size() : next;
      if (!stack.empty()) {
        stack.back()->text += decodeEntities(document.substr(position, end - position));
      }
      position = end;
      continue;
    }
    if (document.substr(position, 4) == "<!--") {
      const size_t end = document.find("-->", position + 4);
      if (end == std::string_view::npos) {
        return std::nullopt;
      }
      position = end + 3;
      continue;
    }
    if (document.substr(position, 9) == "<![CDATA[") {
      const size_t end = document.find("]]>", position + 9);
      if (end == std::string_view::npos) {
        return std::nullopt;
      }
      if (!stack.empty()) {
        stack.back()->text.append(document.substr(position + 9, end - position - 9));
      }
      position = end + 3;
      continue;
    }
    if (document.substr(position, 2) == "<?") {
      const size_t end = document.find("?>", position + 2);
      if (end == std::string_view::npos) {
        return std::nullopt;
      }
      position = end + 2;
      continue;
    }
    if (document.substr(position, 9) == "<!DOCTYPE") {
      const size_t end = document.find('>', position + 9);
      if (end == std::string_view::npos) {
        return std::nullopt;
      }
      position = end + 1;
      continue;
    }
    if (document.substr(position, 2) == "</") {
      const size_t end = document.find('>', position + 2);
      if (end == std::string_view::npos || stack.empty()) {
        return std::nullopt;
      }
      const std::string_view closingName = trimView(document.substr(position + 2,
          end - position - 2));
      if (closingName != stack.back()->name) {
        return std::nullopt;
      }
      stack.pop_back();
      position = end + 1;
      continue;
    }

    // Start tag.
    size_t cursor = position + 1;
    while (cursor < document.size() && !isSpace(document[cursor]) && document[cursor] != '>' &&
        document[cursor] != '/') {
      ++cursor;
    }
    if (cursor == position + 1) {
      return std::nullopt;
    }
    XmlNode node;
    node.name = std::string(document.substr(position + 1, cursor - position - 1));
    bool selfClosing = false;
    while (cursor < document.size()) {
      while (cursor < document.size() && isSpace(document[cursor])) {
        ++cursor;
      }
      if (cursor >= document.size()) {
        return std::nullopt;
      }
      if (document[cursor] == '>') {
        ++cursor;
        break;
      }
      if (document[cursor] == '/') {
        ++cursor;
        if (cursor >= document.size() || document[cursor] != '>') {
          return std::nullopt;
        }
        selfClosing = true;
        ++cursor;
        break;
      }
      const size_t nameStart = cursor;
      while (cursor < document.size() && !isSpace(document[cursor]) &&
          document[cursor] != '=' && document[cursor] != '>') {
        ++cursor;
      }
      const std::string_view attributeName = document.substr(nameStart, cursor - nameStart);
      while (cursor < document.size() && isSpace(document[cursor])) {
        ++cursor;
      }
      if (cursor >= document.size() || document[cursor] != '=') {
        return std::nullopt;
      }
      ++cursor;
      while (cursor < document.size() && isSpace(document[cursor])) {
        ++cursor;
      }
      if (cursor >= document.size() || (document[cursor] != '"' && document[cursor] != '\'')) {
        return std::nullopt;
      }
      const char quote = document[cursor++];
      const size_t valueStart = cursor;
      const size_t valueEnd = document.find(quote, cursor);
      if (valueEnd == std::string_view::npos) {
        return std::nullopt;
      }
      node.attributes.emplace_back(std::string(attributeName),
          decodeEntities(document.substr(valueStart, valueEnd - valueStart)));
      cursor = valueEnd + 1;
    }
    if (!stack.empty()) {
      stack.back()->children.push_back(std::move(node));
      if (!selfClosing) {
        stack.push_back(&stack.back()->children.back());
      }
    } else {
      if (root.has_value()) {
        return std::nullopt;
      }
      root = std::move(node);
      if (!selfClosing) {
        stack.push_back(&root.value());
      }
    }
    position = cursor;
  }
  if (!stack.empty() || !root.has_value()) {
    return std::nullopt;
  }
  return root;
}

} // namespace coral
