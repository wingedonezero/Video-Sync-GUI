// An XML file as a tree of elements, for Subtitle Edit's word and rule
// lists. Read with expat, the parser Python's own xml.etree.ElementTree is
// built on, and laid out the way ElementTree lays a document out, so the
// ports of the Python code that walk these files read the same things:
//
//   tag         the element's name; with a namespace, "{uri}name"
//   attributes  in the document's order; names as tags are named
//   text        the character data between the element's start and its
//               first child (or its end); what comes after a child is not
//               kept (ElementTree calls that the child's tail, and nothing
//               in the app reads it)
//
// Comments and processing instructions are passed over.

#ifndef VSG_OCR_XML_H
#define VSG_OCR_XML_H

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"

namespace vsg::ocr {

struct XmlElement {
    std::string tag;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::string text;
    std::vector<XmlElement> children;

    // elem.get(name, ""): the attribute's value, or empty when it has none of that name.
    const std::string &get(std::string_view name) const;
    // elem.find(tag): the first direct child of that name, or null.
    const XmlElement *find(std::string_view tag) const;
    // elem.findall(tag): the direct children of that name, in order.
    std::vector<const XmlElement *> findall(std::string_view tag) const;
    // elem.iter(tag): this element when it has that name, and every element below it that has, in document order.
    std::vector<const XmlElement *> iter(std::string_view tag) const;
};

// The document's root element. Fails with OcrXmlUnreadable and expat's own
// words for the fault ("mismatched tag: line 3, column 7").
Result<XmlElement> parse_xml(std::string_view bytes);
// The same of a file; fails the same way when the file cannot be opened.
Result<XmlElement> read_xml_file(const std::string &path);

} // namespace vsg::ocr

#endif
