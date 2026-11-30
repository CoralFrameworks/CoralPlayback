#include <coral/source/xml/Xml.h>

#include <gtest/gtest.h>

namespace coral {
namespace {

TEST(XmlTest, ParsesElementsAttributesAndNamespaces) {
  const auto root = XmlParser::parse(
      "<?xml version=\"1.0\"?>"
      "<!-- comment -->"
      "<mpd:MPD xmlns:mpd=\"urn:mpeg:dash\" type=\"dynamic\">"
      "<Period start=\"PT0S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\"/></AdaptationSet></Period>"
      "</mpd:MPD>");
  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(root->name, "mpd:MPD");
  EXPECT_EQ(root->attribute("type"), "dynamic");
  const auto* period = root->firstChild("Period");
  ASSERT_NE(period, nullptr);
  EXPECT_EQ(period->attribute("start"), "PT0S");
  const auto* adaptation = period->firstChild("AdaptationSet");
  ASSERT_NE(adaptation, nullptr);
  const auto* representation = adaptation->firstChild("Representation");
  ASSERT_NE(representation, nullptr);
  EXPECT_EQ(representation->attribute("id"), "v");
  EXPECT_TRUE(representation->children.empty());
}

TEST(XmlTest, DecodesEntitiesAndCdata) {
  const auto root = XmlParser::parse(
      "<root a=\"a&amp;b\"><child><![CDATA[<raw>]]></child>"
      "<text>&lt;x&gt;&#65;</text></root>");
  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(root->attribute("a"), "a&b");
  ASSERT_NE(root->firstChild("child"), nullptr);
  EXPECT_EQ(root->firstChild("child")->text, "<raw>");
  ASSERT_NE(root->firstChild("text"), nullptr);
  EXPECT_EQ(root->firstChild("text")->text, "<x>A");
}

TEST(XmlTest, RejectsMalformedNesting) {
  EXPECT_FALSE(XmlParser::parse("<a><b></a></b>").has_value());
  EXPECT_FALSE(XmlParser::parse("<a").has_value());
  EXPECT_FALSE(XmlParser::parse("<a attribute=unquoted></a>").has_value());
}

} // namespace
} // namespace coral
