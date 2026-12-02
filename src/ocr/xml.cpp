#include "ocr/xml.h"

#include <format>

#include <expat.h>

#include "base/file_map.h"

namespace vsg::ocr {

namespace {

const std::string kEmpty;

// The tree as it grows. The open elements are the last child of each level,
// so a pointer to one stays good until it is closed: a level only gets a new
// child after its last one was closed.
struct Builder {
    XmlElement root;
    bool have_root = false;
    std::vector<XmlElement *> open;
};

// With namespaces on, expat hands a name out as "uri}name"; ElementTree writes that "{uri}name".
std::string fixed_name(const char *name) {
    const std::string_view view(name);
    return view.find('}') == std::string_view::npos ? std::string(view) : "{" + std::string(view);
}

void on_start(void *user, const XML_Char *name, const XML_Char **attributes) {
    auto &builder = *static_cast<Builder *>(user);
    XmlElement element;
    element.tag = fixed_name(name);
    for (size_t i = 0; attributes[i]; i += 2)
        element.attributes.emplace_back(fixed_name(attributes[i]), attributes[i + 1]);
    if (builder.open.empty()) {
        builder.root = std::move(element);
        builder.have_root = true;
        builder.open.push_back(&builder.root);
    } else {
        XmlElement *parent = builder.open.back();
        parent->children.push_back(std::move(element));
        builder.open.push_back(&parent->children.back());
    }
}

void on_end(void *user, const XML_Char *) {
    auto &builder = *static_cast<Builder *>(user);
    if (!builder.open.empty()) builder.open.pop_back();
}

void on_text(void *user, const XML_Char *text, int length) {
    auto &builder = *static_cast<Builder *>(user);
    // only what stands before the element's first child is its text
    if (!builder.open.empty() && builder.open.back()->children.empty())
        builder.open.back()->text.append(text, static_cast<size_t>(length));
}

void collect(const XmlElement &element, std::string_view tag, std::vector<const XmlElement *> &out) {
    if (element.tag == tag) out.push_back(&element);
    for (const XmlElement &child : element.children) collect(child, tag, out);
}

} // namespace

const std::string &XmlElement::get(std::string_view name) const {
    for (const auto &[key, value] : attributes)
        if (key == name) return value;
    return kEmpty;
}

const XmlElement *XmlElement::find(std::string_view name) const {
    for (const XmlElement &child : children)
        if (child.tag == name) return &child;
    return nullptr;
}

std::vector<const XmlElement *> XmlElement::findall(std::string_view name) const {
    std::vector<const XmlElement *> out;
    for (const XmlElement &child : children)
        if (child.tag == name) out.push_back(&child);
    return out;
}

std::vector<const XmlElement *> XmlElement::iter(std::string_view name) const {
    std::vector<const XmlElement *> out;
    collect(*this, name, out);
    return out;
}

Result<XmlElement> parse_xml(std::string_view bytes) {
    XML_Parser parser = XML_ParserCreateNS(nullptr, '}');
    if (!parser) return fail(Msg::OcrXmlUnreadable, "the XML parser could not be made");
    Builder builder;
    XML_SetUserData(parser, &builder);
    XML_SetElementHandler(parser, on_start, on_end);
    XML_SetCharacterDataHandler(parser, on_text);
    const XML_Status status = XML_Parse(parser, bytes.data(), static_cast<int>(bytes.size()), /*isFinal=*/1);
    std::string fault;
    if (status != XML_STATUS_OK)
        fault = std::format("{}: line {}, column {}", XML_ErrorString(XML_GetErrorCode(parser)),
                            XML_GetCurrentLineNumber64(parser), XML_GetCurrentColumnNumber64(parser));
    XML_ParserFree(parser);
    if (!fault.empty()) return fail(Msg::OcrXmlUnreadable, fault);
    if (!builder.have_root) return fail(Msg::OcrXmlUnreadable, "no element found");
    return std::move(builder.root);
}

Result<XmlElement> read_xml_file(const std::string &path) {
    const Result<MappedFile> file = MappedFile::open(path);
    if (!file) return fail(Msg::OcrXmlUnreadable, file.error().text);
    const std::span<const uint8_t> bytes = file->bytes();
    return parse_xml(std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
}

} // namespace vsg::ocr
