// A build tool, run by mk/modules.mk: turns the Encoding Standard's
// published tables (libs/encoding/: the index-*.txt files and
// encodings.json) into one C++ file of tables for src/base/encoding.cpp.
// The tables in the app are therefore the standard's own files and nothing
// else; nothing is typed in by hand.
//
//   gen-encoding-tables <libs/encoding> <out.inc>
//
// An index file is lines of "<pointer> TAB 0x<code point> TAB <name>"; lines
// that start with "#" are comments. A pointer is a place in the table (the
// standard says, for each encoding, how bytes become a pointer).

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <json.hpp>

namespace {

std::map<uint32_t, uint32_t> read_index(const std::string &folder, const std::string &name) {
    std::ifstream in(folder + "/index-" + name + ".txt");
    if (!in) {
        std::cerr << "cannot read the index " << name << " in " << folder << "\n";
        std::exit(1);
    }
    std::map<uint32_t, uint32_t> index;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        char *end = nullptr;
        const unsigned long pointer = std::strtoul(line.c_str(), &end, 10);
        const unsigned long code = std::strtoul(end, nullptr, 16);
        index[static_cast<uint32_t>(pointer)] = static_cast<uint32_t>(code);
    }
    if (index.empty()) {
        std::cerr << "the index " << name << " is empty\n";
        std::exit(1);
    }
    return index;
}

// The table as an array with one cell per pointer from 0 to the largest; 0 where the index has no entry.
void write_table(std::ostream &out, const std::string &variable, const char *type, const std::map<uint32_t, uint32_t> &index) {
    const uint32_t size = index.rbegin()->first + 1;
    out << "const " << type << " " << variable << "[" << size << "] = {";
    for (uint32_t pointer = 0; pointer < size; pointer++) {
        if (pointer % 16 == 0) out << "\n   ";
        const auto found = index.find(pointer);
        out << " 0x" << std::hex << (found == index.end() ? 0u : found->second) << std::dec << ",";
    }
    out << "\n};\nconst size_t " << variable << "Size = " << size << ";\n\n";
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::cerr << "usage: gen-encoding-tables <folder of the index files> <out.inc>\n";
        return 2;
    }
    const std::string folder = argv[1];
    std::ofstream out(argv[2]);
    out << "// Made by mk/gen_encoding_tables.cpp from the Encoding Standard's files in libs/encoding. Not kept in the repo.\n\n";

    write_table(out, "kJis0208", "uint16_t", read_index(folder, "jis0208"));
    write_table(out, "kJis0212", "uint16_t", read_index(folder, "jis0212"));
    write_table(out, "kEucKr", "uint16_t", read_index(folder, "euc-kr"));
    write_table(out, "kGb18030", "uint16_t", read_index(folder, "gb18030"));
    write_table(out, "kBig5", "char32_t", read_index(folder, "big5")); // (some of its characters are beyond U+FFFF)

    // gb18030's ranges: from this pointer on, the code points run on from this one
    const auto ranges = read_index(folder, "gb18030-ranges");
    out << "const uint32_t kGb18030Ranges[" << ranges.size() << "][2] = {";
    for (const auto &[pointer, code] : ranges) out << "\n    {" << pointer << ", 0x" << std::hex << code << std::dec << "},";
    out << "\n};\n\n";

    // The names and labels of every encoding, and the single-byte ones' tables (128 cells: bytes 0x80 to 0xFF).
    std::ifstream names_file(folder + "/encodings.json");
    const nlohmann::json groups = nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(names_file), std::istreambuf_iterator<char>()));
    std::string labels, singles;
    for (const nlohmann::json &group : groups)
        for (const nlohmann::json &encoding : group["encodings"]) {
            const std::string name = encoding["name"];
            for (const nlohmann::json &label : encoding["labels"]) labels += "    {\"" + label.get<std::string>() + "\", \"" + name + "\"},\n";
            if (group["heading"] != "Legacy single-byte encodings") continue;
            // (ISO-8859-8-I is ISO-8859-8's table under another name)
            std::string file = name == "ISO-8859-8-I" ? "iso-8859-8" : name;
            for (char &c : file) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
            const auto index = read_index(folder, file);
            singles += "    {\"" + name + "\", {";
            for (uint32_t pointer = 0; pointer < 128; pointer++) {
                const auto found = index.find(pointer);
                char cell[16];
                std::snprintf(cell, sizeof cell, "0x%X,", found == index.end() ? 0u : found->second);
                singles += cell;
            }
            singles += "}},\n";
        }
    out << "struct SingleByte {\n    const char *name;\n    uint16_t table[128];\n};\nconst SingleByte kSingleByte[] = {\n" << singles << "};\n\n";
    out << "struct Label {\n    const char *label;\n    const char *name;\n};\nconst Label kLabels[] = {\n" << labels << "};\n";
    out.close();
    if (!out) {
        std::cerr << "cannot write " << argv[2] << "\n";
        return 1;
    }
    return 0;
}
