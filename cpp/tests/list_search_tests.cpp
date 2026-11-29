#include "caliper/list_search.hpp"
#include "caliper/ida_views.hpp"
#include "caliper/string_navigation.hpp"
#include <cassert>
#include <iostream>
using namespace caliper::list_search;
int main(int argc, char** argv) {
    assert(Matcher(L"hello").matches(L"HELLO WORLD"));
    assert(!Matcher(L"hello", {true}).matches(L"HELLO"));
    assert(Matcher(L"call", {false, true}).matches(L"  CALL rax"));
    assert(!Matcher(L"call", {false, true}).matches(L"callback"));
    assert(Matcher(L"^mov\\s+r[abcd]x", {false, false, true}).matches(L"MOV rax, 42"));
    assert(Matcher(L"cpr", {false, false, false, true}).matches(L"Caliper-Pro"));
    bool rejected = false; try { (void)Matcher(L"[", {false, false, true}); } catch (const std::regex_error&) { rejected = true; } assert(rejected);
    const std::vector<std::uint8_t> bytes{0x48, 0x8b, 0xe1, 0xaf, 0x00, 'H', 'i', 0};
    assert(matches_bytes(bytes, 0, parse_pattern(L"48 8B ?? A? 00 \"Hi\" 00")));
    assert(matches_bytes(bytes, 0, parse_pattern(L"4? ?B ?1 AF")));
    assert(!matches_bytes(bytes, 0, parse_pattern(L"48 8C")));
    assert(!matches_bytes(bytes, bytes.size(), parse_pattern(L"00")));
    assert(!matches_bytes(bytes, 7, parse_pattern(L"00 00")));
    assert(matches_bytes(bytes, 5, parse_pattern(L"\"hi\""), false));
    assert(!matches_bytes(bytes, 5, parse_pattern(L"68 69"), false)); // Hex remains literal.
    assert(matches_bytes(std::vector<std::uint8_t>{'H', 0, 'i', 0}, 0, parse_pattern(L"\"Hi\"", true)));
    assert(matches_bytes(std::vector<std::uint8_t>{0xd0, 0x96}, 0, parse_pattern(L"\"Ж\"")));
    assert(!matches_bytes(std::vector<std::uint8_t>{0x61, 0x01}, 0, parse_pattern(L"\"Ł\"", true), false)); // Non-ASCII code units must not be byte-folded.
    for (const auto* bad : {L"", L"GG", L"123", L"\"open", L"\"bad\\q\""}) { rejected = false; try { (void)parse_pattern(bad); } catch (const std::invalid_argument&) { rejected = true; } assert(rejected); }
    caliper::BinaryImage image; image.image_base = 0x400000; image.bytes = {'H','e','l','l','o',0, 'W',0,'o',0,'r',0,'l',0,'d',0,0,0};
    image.sections.push_back({".rdata", 0x1000, 18, 0, 18, 0x40000040});
    caliper::AnalysisDatabase database(std::move(image)); caliper::IdaViews views(database);
    auto rows = views.string_rows(5); assert(rows.size() == 2); assert(rows[0].address == 0x401000 && !rows[0].wide); assert(rows[1].address == 0x401006 && rows[1].wide); assert(rows[1].length == 5);
    assert(views.string_rows(6).empty());
    caliper::BinaryImage nav_image; nav_image.image_base = 0x400000; nav_image.bytes.resize(64);
    nav_image.sections.push_back({".text", 0x1000, 32, 0, 32, 0x60000020});
    nav_image.sections.push_back({".rdata", 0x2000, 32, 32, 32, 0x40000040});
    caliper::AnalysisDatabase nav(std::move(nav_image));
    caliper::Function fn; fn.start = 0x401000; fn.end = 0x401004; caliper::Instruction instruction; instruction.address = fn.start; instruction.size = 4; fn.instructions.push_back(instruction); nav.add_function(std::move(fn)); nav.sort_functions();
    nav.add_xref({0x401000, 0x402000, "data"}); nav.add_xref({0x401000, 0x402000, "duplicate"});
    nav.add_xref({0x401000, 0x402002, "interior"}); nav.add_xref({0x402010, 0x402000, "data-pointer"});
    nav.add_xref({0x401001, 0x402000, "not-an-instruction-start"});
    assert(caliper::is_analyzed_instruction(nav, 0x401000));
    assert(!caliper::is_analyzed_instruction(nav, 0x402010));
    assert((caliper::string_code_references(nav, 0x402000, 5) == std::vector<std::uint64_t>{0x401000}));
    assert(caliper::string_code_references(nav, 0x402000, 0).empty());
    assert(caliper::string_code_references(nav, 0x402008, 4).empty());
    assert(caliper::string_code_fallback(nav, 0x401000) == 0x401000);
    assert(!caliper::string_code_fallback(nav, 0x402000));
    caliper::BinaryImage entry_image; entry_image.image_base = 0x400000; entry_image.entry_point = 0x401000; entry_image.bytes.resize(8); entry_image.sections.push_back({".text", 0x1000, 8, 0, 8, 0x60000020});
    caliper::AnalysisDatabase entry_db(std::move(entry_image)); caliper::Function entry_fn; entry_fn.start = 0x401000; entry_fn.end = 0x401004; entry_fn.instructions.push_back(instruction); entry_db.add_function(std::move(entry_fn)); entry_db.sort_functions();
    assert(caliper::string_code_fallback(entry_db, std::nullopt) == 0x401000);
    assert(caliper::string_code_fallback(entry_db, 0x402000) == 0x401000);
    if (argc == 2) {
        caliper::BinaryImage target; std::string error;
        if (!target.load(argv[1], error)) { std::cerr << error << '\n'; return 1; }
        caliper::AnalysisDatabase target_db(std::move(target)); target_db.discover_basic_xrefs();
        caliper::IdaViews target_views(target_db); const auto target_strings = target_views.string_rows(5);
        std::size_t without_code_refs = 0;
        for (const auto& row : target_strings) {
            const auto refs = caliper::string_code_references(target_db, row.address, row.length * (row.wide ? 2 : 1));
            if (refs.empty()) {
                ++without_code_refs;
                const auto target_fallback = caliper::string_code_fallback(target_db, std::nullopt);
                assert(target_fallback && caliper::is_analyzed_instruction(target_db, *target_fallback));
                assert(*target_fallback != row.address);
            }
        }
        std::cout << "Target checked without execution: " << target_strings.size() << " strings, " << without_code_refs << " without direct code references; fallback opens a validated code instruction\n";
    }
    std::cout << "String table, text matcher and binary pattern tests passed\n";
}
