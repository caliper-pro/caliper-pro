// Included inside gui_main.cpp's anonymous namespace; shares its navigation and theme.
LRESULT CALLBACK dark_list_header_subclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
std::wstring disasm_line_preview(std::uint64_t);
namespace stringui {
HWND list{}, info{};
std::vector<caliper::IdaViews::StringRow> rows;
std::vector<std::size_t> visible;
const caliper::AnalysisDatabase* database{};
std::filesystem::path path;
std::size_t patches{};
std::optional<std::uint64_t> previous_code;
bool returning_from_strings{};
void jump_to_usage(HWND w, std::size_t row);
int sort_column{}; bool ascending = true;
enum { Filter = 4101, Case, Words, Regex, Fuzzy, Ascii, Unicode, Minimum, Refresh, Column, List, Info };
std::wstring control_text(HWND h) { const int n = GetWindowTextLengthW(h); std::wstring s(static_cast<std::size_t>(n) + 1, L'\0'); GetWindowTextW(h, s.data(), n + 1); s.resize(n); return s; }
bool checked(HWND w, int id) { return IsDlgButtonChecked(w, id) == BST_CHECKED; }
std::wstring field(const caliper::IdaViews::StringRow& r, int column) {
    if (column == 0) return wide(r.address_label);
    if (column == 1) { std::wostringstream o; o << std::hex << std::uppercase << r.length; return o.str(); }
    if (column == 2) return r.wide ? L"C16" : L"C";
    return wide(r.text);
}
void sort() {
    std::stable_sort(visible.begin(), visible.end(), [](auto a, auto b) {
        int order = 0;
        if (sort_column < 2) { const auto x = sort_column == 0 ? rows[a].address : rows[a].length, y = sort_column == 0 ? rows[b].address : rows[b].length; order = (x > y) - (x < y); }
        else order = field(rows[a], sort_column).compare(field(rows[b], sort_column));
        return ascending ? order < 0 : order > 0;
    });
}
void filter(HWND w) {
    visible.clear();
    try {
        caliper::list_search::Matcher matcher(control_text(GetDlgItem(w, Filter)), {checked(w, Case), checked(w, Words), checked(w, Regex), checked(w, Fuzzy)});
        const int column = static_cast<int>(SendDlgItemMessageW(w, Column, CB_GETCURSEL, 0, 0)) - 1;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (!checked(w, rows[i].wide ? Unicode : Ascii)) continue;
            bool match = false;
            for (int c = 0; c < 4; ++c) if ((column < 0 || c == column) && matcher.matches(field(rows[i], c))) { match = true; break; }
            if (match) visible.push_back(i);
        }
        sort();
        const auto status = std::to_wstring(visible.size()) + L" / " + std::to_wstring(rows.size()) + L" strings  |  Enter: code usage   X: xrefs   Ctrl+C: copy   Ctrl+F: filter";
        SetWindowTextW(info, status.c_str());
    } catch (const std::exception& e) { SetWindowTextW(info, wide(std::string("Filter error: ") + e.what()).c_str()); }
    ListView_SetItemCountEx(list, static_cast<int>(visible.size()), LVSICF_NOSCROLL);
    InvalidateRect(list, nullptr, TRUE);
}
std::optional<std::size_t> selection() {
    const int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (i < 0 || static_cast<std::size_t>(i) >= visible.size()) return std::nullopt;
    return visible[static_cast<std::size_t>(i)];
}
void jump(HWND w) { if (const auto i = selection()) jump_to_usage(w, *i); }
void xrefs(HWND w) {
    if (const auto i = selection()) {
        const auto old = g_current_address;
        g_current_address = rows[*i].address;
        show_xrefs_popup(GetParent(w), false);
        // Opening/cancelling the chooser must not move View-A onto string data.
        if (active_view_kind() == ViewKind::Strings && g_current_address == rows[*i].address) g_current_address = old;
    }
}
void copy(HWND w, bool address = false) { if (const auto i = selection()) copy_text_to_clipboard(w, field(rows[*i], address ? 0 : 3)); }
LRESULT CALLBACK list_keys(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_KEYDOWN) {
        const auto host = GetParent(w);
        if (wp == VK_RETURN) { jump(host); return 0; }
        if (wp == 'C' && (GetKeyState(VK_CONTROL) & 0x8000)) { copy(host); return 0; }
        if (wp == 'X') { xrefs(host); return 0; }
    }
    return DefSubclassProc(w, msg, wp, lp);
}
LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
            HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, w, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_instance, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_ui_font), TRUE); return h;
        };
        g_strings_filter = make(L"EDIT", L"", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, Filter);
        SendMessageW(g_strings_filter, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter strings... (Ctrl+F)"));
        SendMessageW(g_strings_filter, EM_SETLIMITTEXT, 512, 0);
        make(L"BUTTON", L"Match case", BS_AUTOCHECKBOX | WS_TABSTOP, Case);
        make(L"BUTTON", L"Whole words", BS_AUTOCHECKBOX | WS_TABSTOP, Words);
        make(L"BUTTON", L"Regex", BS_AUTOCHECKBOX | WS_TABSTOP, Regex);
        make(L"BUTTON", L"Fuzzy", BS_AUTOCHECKBOX | WS_TABSTOP, Fuzzy);
        make(L"BUTTON", L"C", BS_AUTOCHECKBOX | WS_TABSTOP, Ascii); CheckDlgButton(w, Ascii, BST_CHECKED);
        make(L"BUTTON", L"C16", BS_AUTOCHECKBOX | WS_TABSTOP, Unicode); CheckDlgButton(w, Unicode, BST_CHECKED);
        make(L"EDIT", L"5", WS_TABSTOP | WS_BORDER | ES_NUMBER, Minimum); SendDlgItemMessageW(w, Minimum, EM_SETLIMITTEXT, 4, 0);
        make(L"BUTTON", L"Rebuild", BS_PUSHBUTTON | WS_TABSTOP, Refresh);
        HWND combo = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, Column);
        for (const auto* value : {L"All columns", L"Address", L"Length (hex)", L"Type", L"String"}) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value));
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
        info = make(L"STATIC", L"", SS_LEFT, Info);
        list = make(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP, List);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
        ListView_SetBkColor(list, THEMED_RGB(24, 27, 32)); ListView_SetTextBkColor(list, THEMED_RGB(24, 27, 32)); ListView_SetTextColor(list, prompt_text_color());
        SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(g_code_font), TRUE);
        int col = 0; for (const auto* name : {L"Address", L"Length", L"Type", L"String"}) { LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = const_cast<wchar_t*>(name); c.cx = col == 0 ? 275 : col == 1 ? 85 : col == 2 ? 65 : 650; ListView_InsertColumn(list, col++, &c); }
        SetWindowSubclass(list, list_keys, 1, 0);
        if (!g_light_theme) SetWindowSubclass(ListView_GetHeader(list), dark_list_header_subclass, 1, 0);
        return 0;
    }
    case WM_SIZE: {
        const int width = LOWORD(lp), height = HIWORD(lp);
        MoveWindow(g_strings_filter, 8, 8, (std::max)(80, width - 165), 25, TRUE); MoveWindow(GetDlgItem(w, Column), (std::max)(90, width - 150), 8, 142, 190, TRUE);
        int x = 8;
        for (auto [id, size] : {std::pair{Case, 100}, {Words, 110}, {Regex, 70}, {Fuzzy, 65}, {Ascii, 45}, {Unicode, 55}, {Minimum, 45}, {Refresh, 82}}) { MoveWindow(GetDlgItem(w, id), x, 40, size, 25, TRUE); x += size + 6; }
        MoveWindow(list, 0, 72, width, (std::max)(0, height - 99), TRUE); MoveWindow(info, 8, (std::max)(72, height - 23), (std::max)(0, width - 16), 22, TRUE); return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == Refresh) refresh_strings_view(true);
        else if ((LOWORD(wp) == Filter && HIWORD(wp) == EN_CHANGE) || (LOWORD(wp) >= Case && LOWORD(wp) <= Unicode && HIWORD(wp) == BN_CLICKED) || (LOWORD(wp) == Column && HIWORD(wp) == CBN_SELCHANGE)) filter(w);
        return 0;
    case WM_NOTIFY: {
        const auto* hdr = reinterpret_cast<NMHDR*>(lp);
        if (hdr->hwndFrom != list) break;
        if (hdr->code == LVN_GETDISPINFOW) {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(lp);
            if ((d->item.mask & LVIF_TEXT) && d->item.iItem >= 0 && static_cast<std::size_t>(d->item.iItem) < visible.size()) {
                const auto value = field(rows[visible[d->item.iItem]], d->item.iSubItem);
                if (d->item.pszText && d->item.cchTextMax > 0) wcsncpy_s(d->item.pszText, d->item.cchTextMax, value.c_str(), _TRUNCATE);
            }
            return 0;
        }
        if (hdr->code == LVN_COLUMNCLICK) { const int c = reinterpret_cast<NMLISTVIEW*>(lp)->iSubItem; if (sort_column == c) ascending = !ascending; else { sort_column = c; ascending = true; } sort(); InvalidateRect(list, nullptr, TRUE); return 0; }
        if (hdr->code == NM_DBLCLK) { jump(w); return 0; }
        break;
    }
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wp) == list) {
            HMENU menu = CreatePopupMenu(); AppendMenuW(menu, MF_STRING, 1, L"Open code using this string\tEnter"); AppendMenuW(menu, MF_STRING, 2, L"Cross-references\tX"); AppendMenuW(menu, MF_STRING, 3, L"Copy string\tCtrl+C"); AppendMenuW(menu, MF_STRING, 4, L"Copy address"); AppendMenuW(menu, MF_STRING, 5, L"Rebuild string list"); AppendMenuW(menu, MF_STRING, 6, L"Show string data in Hex View");
            POINT p{}; GetCursorPos(&p); const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, w, nullptr); DestroyMenu(menu);
            if (command == 1) jump(w); else if (command == 2) xrefs(w); else if (command == 3 || command == 4) copy(w, command == 4); else if (command == 5) refresh_strings_view(true); else if (command == 6) { if (const auto i = selection()) navigate_to_address(GetParent(w), rows[*i].address, 5); }
            return 0;
        }
        break;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: { auto dc = reinterpret_cast<HDC>(wp); SetTextColor(dc, prompt_text_color()); SetBkColor(dc, THEMED_RGB(30, 34, 40)); return reinterpret_cast<LRESULT>(g_background); }
    case WM_ERASEBKGND: { RECT r{}; GetClientRect(w, &r); FillRect(reinterpret_cast<HDC>(wp), &r, g_background); return 1; }
    }
    return DefWindowProcW(w, msg, wp, lp);
}
} // namespace stringui

HWND create_strings_view(HWND parent) {
    WNDCLASSW c{}; c.lpfnWndProc = stringui::proc; c.hInstance = g_instance; c.lpszClassName = L"CaliperStringsTable"; c.hCursor = LoadCursorW(nullptr, IDC_ARROW); RegisterClassW(&c);
    return CreateWindowExW(0, c.lpszClassName, L"Strings", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 100, 100, parent, nullptr, g_instance, nullptr);
}
void refresh_strings_view(bool rescan) {
    using namespace stringui;
    if (!g_strings_view || !list) return;
    if (!g_database) { rows.clear(); database = nullptr; previous_code.reset(); returning_from_strings = false; filter(g_strings_view); return; }
    if (database != g_database.get() || path != g_database->image().path) previous_code.reset();
    if (caliper::is_analyzed_instruction(*g_database, g_current_address)) previous_code = g_current_address;
    returning_from_strings = true;
    if (rescan || database != g_database.get() || path != g_database->image().path || patches != g_patch_undo.size()) {
        BOOL valid{}; const auto minimum = GetDlgItemInt(g_strings_view, Minimum, &valid, FALSE);
        if (!valid || minimum < 1 || minimum > 4095) { SetWindowTextW(info, L"Minimum length must be between 1 and 4095. Set it, then click Rebuild."); return; }
        SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        rows = ida_views(*g_database).string_rows(minimum);
        database = g_database.get(); path = g_database->image().path; patches = g_patch_undo.size();
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    }
    filter(g_strings_view);
}

namespace searchui {
struct Options { std::wstring query; bool bytes{}, match_case{}, regex{}, up{}, all{}, utf16{}; };
struct Hit { std::uint64_t address{}; std::wstring text; };
std::optional<Options> last;
bool last_bytes{};
constexpr int RepeatBytes = 1460;
struct Dialog { Options value; };
std::vector<BYTE> dialog_template(const wchar_t* title, bool bytes) {
    std::vector<BYTE> d(sizeof(DLGTEMPLATE), 0); DLGTEMPLATE h{}; h.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT; h.cdit = 9; h.cx = 350; h.cy = 138; std::memcpy(d.data(), &h, sizeof(h));
    prompt_word(d, 0); prompt_word(d, 0); prompt_string(d, title); prompt_word(d, 9); prompt_string(d, L"Segoe UI");
    auto add = [&](DWORD style, short x, short y, short width, short height, WORD id, WORD type, const wchar_t* text) { while (d.size() & 3) d.push_back(0); DLGITEMTEMPLATE item{}; item.style = WS_CHILD | WS_VISIBLE | style; item.x = x; item.y = y; item.cx = width; item.cy = height; item.id = id; const auto p = d.size(); d.resize(p + sizeof(item)); std::memcpy(d.data() + p, &item, sizeof(item)); prompt_word(d, 0xffff); prompt_word(d, type); prompt_string(d, text); prompt_word(d, 0); };
    add(SS_LEFT, 10, 9, 330, 12, 100, 0x82, bytes ? L"Hex bytes, ?/??/A? wildcards and quoted text:" : L"Text to find in the disassembly:");
    add(WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 10, 24, 330, 15, 101, 0x81, L"");
    add(BS_AUTOCHECKBOX | WS_TABSTOP, 10, 49, 100, 12, 102, 0x80, L"Match case");
    add(BS_AUTOCHECKBOX | WS_TABSTOP, 125, 49, 205, 12, 103, 0x80, bytes ? L"Quoted strings: UTF-16LE (otherwise UTF-8)" : L"Regular expression (ECMAScript)");
    add(BS_AUTOCHECKBOX | WS_TABSTOP, 10, 69, 100, 12, 104, 0x80, L"Search up");
    add(BS_AUTOCHECKBOX | WS_TABSTOP, 125, 69, 205, 12, 105, 0x80, L"Find all occurrences");
    add(SS_LEFT, 10, 90, 330, 12, 106, 0x82, bytes ? L"Examples: 48 8B ?? A? 00   or   \"hello\" 00" : L"Alt+T: text   Ctrl+T: next text   Alt+B: bytes   Ctrl+B: next bytes");
    add(BS_OWNERDRAW | WS_TABSTOP, 215, 113, 58, 16, IDOK, 0x80, L"OK"); add(BS_OWNERDRAW | WS_TABSTOP, 282, 113, 58, 16, IDCANCEL, 0x80, L"Cancel");
    return d;
}
INT_PTR CALLBACK dialog_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = reinterpret_cast<Dialog*>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        ctx = reinterpret_cast<Dialog*>(lp); SetWindowLongPtrW(w, DWLP_USER, lp);
        const BOOL dark = !g_light_theme; DwmSetWindowAttribute(w, 20, &dark, sizeof(dark));
        SetDlgItemTextW(w, 101, ctx->value.query.c_str()); SendDlgItemMessageW(w, 101, EM_SETLIMITTEXT, 512, 0);
        CheckDlgButton(w, 102, ctx->value.match_case ? BST_CHECKED : BST_UNCHECKED); CheckDlgButton(w, 103, (ctx->value.bytes ? ctx->value.utf16 : ctx->value.regex) ? BST_CHECKED : BST_UNCHECKED); CheckDlgButton(w, 104, ctx->value.up ? BST_CHECKED : BST_UNCHECKED); CheckDlgButton(w, 105, ctx->value.all ? BST_CHECKED : BST_UNCHECKED);
        SetFocus(GetDlgItem(w, 101)); SendDlgItemMessageW(w, 101, EM_SETSEL, 0, -1); return FALSE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK && ctx) {
        ctx->value.query = stringui::control_text(GetDlgItem(w, 101)); ctx->value.match_case = IsDlgButtonChecked(w, 102) == BST_CHECKED; ctx->value.utf16 = ctx->value.regex = IsDlgButtonChecked(w, 103) == BST_CHECKED; ctx->value.up = IsDlgButtonChecked(w, 104) == BST_CHECKED; ctx->value.all = IsDlgButtonChecked(w, 105) == BST_CHECKED;
        try { if (ctx->value.bytes) (void)caliper::list_search::parse_pattern(ctx->value.query, ctx->value.utf16); else { if (ctx->value.query.empty()) throw std::invalid_argument("Enter text to find"); (void)caliper::list_search::Matcher(ctx->value.query, {ctx->value.match_case, false, ctx->value.regex, false}); } }
        catch (const std::exception& e) { MessageBoxW(w, wide(e.what()).c_str(), L"Invalid search", MB_ICONWARNING); return TRUE; }
        EndDialog(w, IDOK); return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { EndDialog(w, IDCANCEL); return TRUE; }
    if (msg == WM_DRAWITEM) { prompt_draw_button(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE; }
    if (msg == WM_CTLCOLORDLG) return reinterpret_cast<INT_PTR>(g_background);
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN || msg == WM_CTLCOLOREDIT) { auto dc = reinterpret_cast<HDC>(wp); SetTextColor(dc, prompt_text_color()); SetBkColor(dc, THEMED_RGB(30, 34, 40)); return reinterpret_cast<INT_PTR>(g_background); }
    return FALSE;
}
std::optional<Options> text_last, bytes_last;
std::vector<Hit> find(const Options& o, bool& stopped) {
    std::vector<Hit> hits; stopped = false; if (!g_database) return hits;
    constexpr std::size_t limit = 100000;
    if (o.bytes) {
        const auto pattern = caliper::list_search::parse_pattern(o.query, o.utf16);
        const auto& image = g_database->image();
        for (const auto& section : image.sections) {
            const auto begin = static_cast<std::size_t>(section.raw_offset), end = (std::min)(image.bytes.size(), begin + section.raw_size);
            if (begin > end || pattern.size() > end - begin) continue;
            for (auto i = begin; i <= end - pattern.size(); ++i) {
                if ((i & 4095) == 0 && (GetAsyncKeyState(VK_CANCEL) & 0x8000)) { stopped = true; return hits; }
                if (caliper::list_search::matches_bytes(image.bytes, i, pattern, o.match_case)) { hits.push_back({image.image_base + section.rva + (i - begin), o.query}); if (hits.size() == limit) { stopped = true; return hits; } }
            }
        }
    } else {
        caliper::list_search::Matcher matcher(o.query, {o.match_case, false, o.regex, false});
        for (const auto& f : g_database->functions()) for (const auto& instruction : f.instructions) {
            if (GetAsyncKeyState(VK_CANCEL) & 0x8000) { stopped = true; return hits; }
            auto line = wide(ida_views(*g_database).format_instruction(instruction));
            if (matcher.matches(line)) { hits.push_back({instruction.address, std::move(line)}); if (hits.size() == limit) { stopped = true; return hits; } }
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return hits;
}
struct Results { const std::vector<Hit>* hits{}; std::optional<std::uint64_t> selected; };
INT_PTR CALLBACK results_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<Results*>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        state = reinterpret_cast<Results*>(lp); SetWindowLongPtrW(w, DWLP_USER, lp);
        const BOOL dark = !g_light_theme; DwmSetWindowAttribute(w, 20, &dark, sizeof(dark));
        RECT r{}; GetClientRect(w, &r);
        HWND list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_OWNERDATA, 8, 8, r.right - 16, r.bottom - 42, w, reinterpret_cast<HMENU>(401), g_instance, nullptr);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER); ListView_SetBkColor(list, THEMED_RGB(24, 27, 32)); ListView_SetTextBkColor(list, THEMED_RGB(24, 27, 32)); ListView_SetTextColor(list, prompt_text_color()); SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(g_code_font), TRUE);
        int col = 0; for (const auto* name : {L"Address", L"Match"}) { LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = const_cast<wchar_t*>(name); c.cx = col ? 650 : 160; ListView_InsertColumn(list, col++, &c); }
        ListView_SetItemCount(list, static_cast<int>(state->hits->size()));
        if (!g_light_theme) SetWindowSubclass(ListView_GetHeader(list), dark_list_header_subclass, 1, 0);
        HWND ok = CreateWindowW(L"BUTTON", L"Jump", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, r.right - 174, r.bottom - 30, 78, 24, w, reinterpret_cast<HMENU>(IDOK), g_instance, nullptr);
        CreateWindowW(L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE | WS_TABSTOP, r.right - 88, r.bottom - 30, 78, 24, w, reinterpret_cast<HMENU>(IDCANCEL), g_instance, nullptr);
        SendMessageW(w, DM_SETDEFID, IDOK, 0); SendMessageW(ok, WM_SETFONT, reinterpret_cast<WPARAM>(g_ui_font), TRUE);
        ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); SetFocus(list); return FALSE;
    }
    if (msg == WM_NOTIFY && state) {
        auto* hdr = reinterpret_cast<NMHDR*>(lp);
        if (hdr->code == LVN_GETDISPINFOW) {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(lp); if (d->item.iItem < 0 || static_cast<std::size_t>(d->item.iItem) >= state->hits->size()) return TRUE;
            const auto& hit = (*state->hits)[d->item.iItem]; std::wostringstream text; if (!d->item.iSubItem) text << L"0x" << std::hex << std::uppercase << hit.address; else text << hit.text;
            if ((d->item.mask & LVIF_TEXT) && d->item.pszText && d->item.cchTextMax > 0) wcsncpy_s(d->item.pszText, d->item.cchTextMax, text.str().c_str(), _TRUNCATE); return TRUE;
        }
        if (hdr->code == NM_DBLCLK) { SendMessageW(w, WM_COMMAND, IDOK, 0); return TRUE; }
    }
    if (msg == WM_COMMAND && state) {
        if (LOWORD(wp) == IDCANCEL) { EndDialog(w, IDCANCEL); return TRUE; }
        if (LOWORD(wp) == IDOK) { const int i = ListView_GetNextItem(GetDlgItem(w, 401), -1, LVNI_SELECTED); if (i >= 0 && static_cast<std::size_t>(i) < state->hits->size()) { state->selected = (*state->hits)[i].address; EndDialog(w, IDOK); } return TRUE; }
    }
    if (msg == WM_CTLCOLORDLG) return reinterpret_cast<INT_PTR>(g_background);
    return FALSE;
}
void execute(HWND w, const Options& o, bool repeat) {
    try {
        SetCursor(LoadCursorW(nullptr, IDC_WAIT)); bool stopped{}; const auto hits = find(o, stopped); SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        if (hits.empty()) { MessageBoxW(w, stopped ? L"Search interrupted (Ctrl+Break)." : L"No matches found.", L"Search", MB_ICONINFORMATION); return; }
        if (o.all && !repeat) {
            std::vector<BYTE> data(sizeof(DLGTEMPLATE), 0); DLGTEMPLATE d{}; d.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT; d.cx = 580; d.cy = 300; std::memcpy(data.data(), &d, sizeof(d)); prompt_word(data, 0); prompt_word(data, 0); const auto title = L"Search results: " + std::to_wstring(hits.size()) + (stopped ? L" (partial: interrupted or limit reached)" : L""); prompt_string(data, title.c_str()); prompt_word(data, 9); prompt_string(data, L"Segoe UI"); Results context{&hits, {}}; DialogBoxIndirectParamW(g_instance, reinterpret_cast<DLGTEMPLATE*>(data.data()), w, results_proc, reinterpret_cast<LPARAM>(&context)); if (context.selected) navigate_to_address(w, *context.selected, o.bytes ? 5 : 1); return;
        }
        const Hit* chosen = nullptr;
        if (!o.up) { for (const auto& h : hits) if (repeat ? h.address > g_current_address : h.address >= g_current_address) { chosen = &h; break; } }
        else { for (auto i = hits.rbegin(); i != hits.rend(); ++i) if (repeat ? i->address < g_current_address : i->address <= g_current_address) { chosen = &*i; break; } }
        const bool wrapped = !chosen; if (!chosen) chosen = o.up ? &hits.back() : &hits.front();
        navigate_to_address(w, chosen->address, o.bytes ? 5 : 1);
        SetWindowTextW(g_status, stopped ? L"Partial search results (Ctrl+Break or 100000 matches limit)." : wrapped ? L"Search wrapped around the address range." : L"Match found. Ctrl+T: next text; Ctrl+B: next bytes.");
    } catch (const std::exception& e) { SetCursor(LoadCursorW(nullptr, IDC_ARROW)); MessageBoxW(w, wide(e.what()).c_str(), L"Search error", MB_ICONWARNING); }
}
void open(HWND w, bool bytes) {
    if (!g_database) { MessageBoxW(w, L"Open a binary first.", L"Search", MB_ICONINFORMATION); return; }
    auto& saved = bytes ? bytes_last : text_last; Dialog state{saved.value_or(Options{})}; state.value.bytes = bytes;
    auto data = dialog_template(bytes ? L"Binary search" : L"Text search", bytes);
    if (DialogBoxIndirectParamW(g_instance, reinterpret_cast<DLGTEMPLATE*>(data.data()), w, dialog_proc, reinterpret_cast<LPARAM>(&state)) == IDOK) { saved = state.value; last_bytes = bytes; execute(w, state.value, false); }
}
void repeat(HWND w, bool bytes) { auto& saved = bytes ? bytes_last : text_last; if (!saved) open(w, bytes); else { last_bytes = bytes; execute(w, *saved, true); } }
} // namespace searchui
void stringui::jump_to_usage(HWND w, std::size_t row) {
    if (!g_database || row >= rows.size()) return;
    const auto& string = rows[row];
    const auto refs = caliper::string_code_references(*g_database, string.address, string.length * (string.wide ? 2 : 1));
    if (refs.empty()) {
        returning_from_strings = false;
        navigate_to_address(GetParent(w), string.address, 1);
        SetFocus(g_editor);
        SetWindowTextW(g_status, L"Opened string in IDA View-A (Text).");
        return;
    }
    const int mode = g_view_a_graph_mode ? 0 : 1;
    if (refs.size() == 1) { navigate_to_address(GetParent(w), refs.front(), mode); SetFocus(mode == 0 ? g_view : g_editor); return; }
    std::vector<searchui::Hit> hits;
    for (const auto address : refs) hits.push_back({address, disasm_line_preview(address)});
    std::vector<BYTE> data(sizeof(DLGTEMPLATE), 0); DLGTEMPLATE d{}; d.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT; d.cx = 580; d.cy = 300; std::memcpy(data.data(), &d, sizeof(d));
    prompt_word(data, 0); prompt_word(data, 0); prompt_string(data, L"Code references to string — choose where to open View-A"); prompt_word(data, 9); prompt_string(data, L"Segoe UI");
    searchui::Results context{&hits, {}};
    DialogBoxIndirectParamW(g_instance, reinterpret_cast<DLGTEMPLATE*>(data.data()), GetParent(w), searchui::results_proc, reinterpret_cast<LPARAM>(&context));
    if (context.selected) { navigate_to_address(GetParent(w), *context.selected, mode); SetFocus(mode == 0 ? g_view : g_editor); }
}
void restore_code_after_strings() {
    using namespace stringui;
    if (!returning_from_strings || !g_database) return;
    returning_from_strings = false;
    if (caliper::is_analyzed_instruction(*g_database, g_current_address)) return;
    if (previous_code && caliper::is_analyzed_instruction(*g_database, *previous_code)) {
        g_current_address = *previous_code;
        g_listing = listing_text_at(*g_database, g_current_address);
    }
}
void search_binary(HWND window) {
    if (active_view_kind() == ViewKind::Strings) { SetFocus(g_strings_filter); SendMessageW(g_strings_filter, EM_SETSEL, 0, -1); return; }
    searchui::open(window, false);
}
void search_next(HWND window) { searchui::repeat(window, false); }
