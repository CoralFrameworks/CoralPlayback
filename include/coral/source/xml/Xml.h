/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#ifndef CORAL_PLAYBACK_SOURCE_XML_XML_H
#define CORAL_PLAYBACK_SOURCE_XML_XML_H

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coral {

/**
 * A small, namespace-preserving XML DOM for manifests.
 *
 * <p>This is deliberately not a validating XML library. It handles the subset used by DASH,
 * SmoothStreaming and other streaming manifests: declarations, comments, CDATA, self-closing
 * elements, attributes with single or double quotes, entity decoding and namespace prefixes. The
 * qualified element/attribute names are preserved (`cenc:default_KID`, `mspr:pro`, ...), which is
 * what the protocol parsers need.
 */
struct XmlNode final {
  std::string name;
  std::vector<std::pair<std::string, std::string>> attributes;
  std::vector<XmlNode> children;
  std::string text;

  [[nodiscard]] bool hasAttribute(std::string_view attributeName) const;
  [[nodiscard]] std::string attribute(std::string_view attributeName) const;
  [[nodiscard]] const XmlNode* firstChild(std::string_view childName) const;
  [[nodiscard]] std::vector<const XmlNode*> childrenNamed(std::string_view childName) const;
};

class XmlParser final {
public:
  XmlParser() = delete;

  /** Parses a document and returns its root element, or nullopt on malformed input. */
  [[nodiscard]] static std::optional<XmlNode> parse(std::string_view document);

  /** Decodes the five predefined XML entities and numeric character references. */
  [[nodiscard]] static std::string decodeEntities(std::string_view text);
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_XML_XML_H
