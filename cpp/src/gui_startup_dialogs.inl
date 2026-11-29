// Included inside gui_main.cpp's anonymous namespace before wWinMain.
// Provides the IDA Pro 9.5-style themed About and Quick start startup dialogs
// plus registry persistence for "Display at startup" and recent files.

namespace startupui {

bool reg_read_dword(const wchar_t* name, DWORD& out) {
    DWORD type = 0, val = 0, sz = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Caliper-Pro", name,
                     RRF_RT_REG_DWORD, &type, &val, &sz) == ERROR_SUCCESS) {
        out = val;
        return true;
    }
    return false;
}

void reg_write_dword(const wchar_t* name, DWORD value) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Caliper-Pro", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
    }
}

std::vector<std::wstring> load_recent_files() {
    std::vector<std::wstring> files;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Caliper-Pro\\RecentFiles", 0, KEY_READ, &key) != ERROR_SUCCESS)
        return files;
    for (int i = 0; i < 16; ++i) {
        wchar_t name[32]{};
        swprintf_s(name, L"RecentFile%d", i);
        wchar_t buf[1024]{};
        DWORD type = 0, sz = sizeof(buf);
        if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &sz) == ERROR_SUCCESS &&
            type == REG_SZ && buf[0]) {
            files.emplace_back(buf);
        }
    }
    RegCloseKey(key);
    return files;
}

void save_recent_files(const std::vector<std::wstring>& files) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Caliper-Pro\\RecentFiles", 0, nullptr, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    for (int i = 0; i < 16; ++i) {
        wchar_t name[32]{};
        swprintf_s(name, L"RecentFile%d", i);
        if (i < static_cast<int>(files.size())) {
            const auto& s = files[static_cast<std::size_t>(i)];
            const DWORD bytes = static_cast<DWORD>((s.size() + 1) * sizeof(wchar_t));
            RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(s.c_str()), bytes);
        } else {
            RegDeleteValueW(key, name);
        }
    }
    RegCloseKey(key);
}

HBITMAP load_png_resource(UINT res_id, int& out_w, int& out_h) {
    out_w = 0;
    out_h = 0;
    HRSRC res = FindResourceW(g_instance, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!res) return nullptr;
    const DWORD size = SizeofResource(g_instance, res);
    HGLOBAL mem = LoadResource(g_instance, res);
    if (!mem || size == 0) return nullptr;
    const void* bytes = LockResource(mem);
    if (!bytes) return nullptr;

    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool com_owned = (com_hr == S_OK || com_hr == S_FALSE);

    HBITMAP bmp = nullptr;
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;

    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<void*>(bytes)), size)) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                        WICBitmapDitherTypeNone, nullptr, 0.0,
                                        WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(converter->GetSize(&w, &h)) && w > 0 && h > 0) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = static_cast<LONG>(w);
            bmi.bmiHeader.biHeight = -static_cast<LONG>(h);
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HDC screen_dc = GetDC(nullptr);
            HBITMAP dib = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (screen_dc) ReleaseDC(nullptr, screen_dc);
            if (dib && bits) {
                const UINT stride = w * 4;
                if (SUCCEEDED(converter->CopyPixels(nullptr, stride, stride * h, static_cast<BYTE*>(bits)))) {
                    bmp = dib;
                    out_w = static_cast<int>(w);
                    out_h = static_cast<int>(h);
                } else {
                    DeleteObject(dib);
                }
            }
        }
    }

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (com_owned) CoUninitialize();
    return bmp;
}

void draw_bitmap_alpha_fit(HDC dc, HBITMAP bmp, int src_w, int src_h, RECT dst, bool keep_aspect) {
    if (!bmp || src_w <= 0 || src_h <= 0) return;
    const int dst_w = dst.right - dst.left;
    const int dst_h = dst.bottom - dst.top;
    if (dst_w <= 0 || dst_h <= 0) return;

    int draw_x = dst.left;
    int draw_y = dst.top;
    int draw_w = dst_w;
    int draw_h = dst_h;
    if (keep_aspect) {
        const double sx = static_cast<double>(dst_w) / static_cast<double>(src_w);
        const double sy = static_cast<double>(dst_h) / static_cast<double>(src_h);
        const double scale = (std::min)(sx, sy);
        draw_w = (std::max)(1, static_cast<int>(src_w * scale));
        draw_h = (std::max)(1, static_cast<int>(src_h * scale));
        draw_x = dst.left + (dst_w - draw_w) / 2;
        draw_y = dst.top + (dst_h - draw_h) / 2;
    }

    HDC mem = CreateCompatibleDC(dc);
    HBITMAP old_bmp = reinterpret_cast<HBITMAP>(SelectObject(mem, bmp));
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(dc, draw_x, draw_y, draw_w, draw_h, mem, 0, 0, src_w, src_h, bf);
    SelectObject(mem, old_bmp);
    DeleteDC(mem);
}

void center_dialog(HWND w) {
    RECT own{};
    MONITORINFO mi{sizeof(mi)};
    if (HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTOPRIMARY); mon && GetMonitorInfoW(mon, &mi)) {
        own = mi.rcWork;
    } else if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &own, 0)) {
        GetWindowRect(GetDesktopWindow(), &own);
    }
    RECT box{};
    GetWindowRect(w, &box);
    const int x = own.left + ((own.right - own.left) - (box.right - box.left)) / 2;
    const int y = own.top + ((own.bottom - own.top) - (box.bottom - box.top)) / 2;
    SetWindowPos(w, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

struct AboutState {
    HFONT bold_font{};
    HFONT link_font{};
    HBITMAP card_bmp{};
    int card_w{};
    int card_h{};
};

INT_PTR CALLBACK about_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<AboutState*>(GetWindowLongPtrW(w, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<AboutState*>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        if (g_small_icon) {
            SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_small_icon));
            SendMessageW(w, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_small_icon));
        }
        const BOOL dark = !g_light_theme;
        DwmSetWindowAttribute(w, 20, &dark, sizeof(dark));
        const COLORREF cap = g_light_theme ? RGB(240, 240, 240) : THEMED_RGB(30, 34, 40);
        DwmSetWindowAttribute(w, 35, &cap, sizeof(cap));
        st->bold_font = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        st->link_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, TRUE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        st->card_bmp = load_png_resource(101, st->card_w, st->card_h);
        if (st->bold_font) SendDlgItemMessageW(w, 101, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
        if (st->link_font) SendDlgItemMessageW(w, 103, WM_SETFONT, reinterpret_cast<WPARAM>(st->link_font), TRUE);
        SendMessageW(w, DM_SETDEFID, IDOK, 0);
        center_dialog(w);
        SetFocus(GetDlgItem(w, IDOK));
        return FALSE;
    }
    case WM_DESTROY:
        if (st) {
            if (st->bold_font) DeleteObject(st->bold_font);
            if (st->link_font) DeleteObject(st->link_font);
            if (st->card_bmp) DeleteObject(st->card_bmp);
        }
        return FALSE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        RECT rc{};
        GetClientRect(w, &rc);
        RECT outer{8, 8, rc.right - 8, rc.bottom - 8};
        HBRUSH border = CreateSolidBrush(g_light_theme ? RGB(190, 195, 202) : THEMED_RGB(52, 64, 74));
        FrameRect(dc, &outer, border);
        DeleteObject(border);

        RECT card{12, 12, 102, 118};
        MapDialogRect(w, &card);
        if (st && st->card_bmp) {
            draw_bitmap_alpha_fit(dc, st->card_bmp, st->card_w, st->card_h, card, true);
        } else {
            HBRUSH fallback = CreateSolidBrush(THEMED_RGB(20, 26, 36));
            FillRect(dc, &card, fallback);
            DeleteObject(fallback);
        }
        HBRUSH card_edge = CreateSolidBrush(THEMED_RGB(52, 64, 74));
        FrameRect(dc, &card, card_edge);
        DeleteObject(card_edge);
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
        return g_light_theme ? static_cast<INT_PTR>(reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE)))
                             : reinterpret_cast<INT_PTR>(g_background);
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        const bool is_link = reinterpret_cast<HWND>(lp) == GetDlgItem(w, 103);
        SetTextColor(dc, is_link ? (g_light_theme ? RGB(0, 90, 180) : RGB(86, 172, 238)) : prompt_text_color());
        if (g_light_theme) { SetBkColor(dc, GetSysColor(COLOR_BTNFACE)); return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_BTNFACE)); }
        SetBkColor(dc, THEMED_RGB(30, 34, 40));
        return reinterpret_cast<INT_PTR>(g_background);
    }
    case WM_SETCURSOR:
        if (reinterpret_cast<HWND>(wp) == GetDlgItem(w, 103)) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            SetWindowLongPtrW(w, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        break;
    case WM_DRAWITEM:
        prompt_draw_button(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == 103 && HIWORD(wp) == STN_CLICKED) {
            ShellExecuteW(w, L"open", L"https://caliper-pro.github.io/", nullptr, nullptr, SW_SHOWNORMAL);
            return TRUE;
        }
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            EndDialog(w, LOWORD(wp));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

enum class QuickAction { None, NewFile, GoEmpty, PreviousFile };

struct QuickStartState {
    std::vector<std::wstring> recent;
    QuickAction action{QuickAction::None};
    std::wstring selected_file;
    bool display_at_startup{true};
    HBITMAP logo_bmp{};
    int logo_w{};
    int logo_h{};
};

INT_PTR CALLBACK quick_start_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<QuickStartState*>(GetWindowLongPtrW(w, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<QuickStartState*>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        if (g_small_icon) {
            SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_small_icon));
            SendMessageW(w, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_small_icon));
        }
        const BOOL dark = !g_light_theme;
        DwmSetWindowAttribute(w, 20, &dark, sizeof(dark));
        const COLORREF cap = g_light_theme ? RGB(240, 240, 240) : THEMED_RGB(30, 34, 40);
        DwmSetWindowAttribute(w, 35, &cap, sizeof(cap));
        st->logo_bmp = load_png_resource(102, st->logo_w, st->logo_h);
        HWND list = GetDlgItem(w, 204);
        SendMessageW(list, LB_SETITEMHEIGHT, 0, 20);
        for (const auto& f : st->recent) {
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(f.c_str()));
        }
        if (!st->recent.empty()) SendMessageW(list, LB_SETCURSEL, 0, 0);
        CheckDlgButton(w, 205, st->display_at_startup ? BST_CHECKED : BST_UNCHECKED);
        SendMessageW(w, DM_SETDEFID, 201, 0);
        center_dialog(w);
        SetFocus(GetDlgItem(w, st->recent.empty() ? 201 : 204));
        return FALSE;
    }
    case WM_DESTROY:
        if (st && st->logo_bmp) {
            DeleteObject(st->logo_bmp);
            st->logo_bmp = nullptr;
        }
        return FALSE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        RECT badge{246, 6, 320, 74};
        MapDialogRect(w, &badge);
        if (st && st->logo_bmp) {
            draw_bitmap_alpha_fit(dc, st->logo_bmp, st->logo_w, st->logo_h, badge, true);
        }
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
        return g_light_theme ? static_cast<INT_PTR>(reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE)))
                             : reinterpret_cast<INT_PTR>(g_background);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, prompt_text_color());
        if (g_light_theme) { SetBkColor(dc, GetSysColor(COLOR_BTNFACE)); return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_BTNFACE)); }
        SetBkColor(dc, THEMED_RGB(30, 34, 40));
        return reinterpret_cast<INT_PTR>(g_background);
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, prompt_text_color());
        if (g_light_theme) { SetBkColor(dc, RGB(255, 255, 255)); return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH)); }
        SetBkColor(dc, THEMED_RGB(24, 27, 32));
        return reinterpret_cast<INT_PTR>(g_panel);
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (item.CtlID == 204 && item.itemID != static_cast<UINT>(-1) && st && item.itemID < st->recent.size()) {
            const bool sel = (item.itemState & ODS_SELECTED) != 0;
            const COLORREF bg = g_light_theme
                ? (sel ? RGB(204, 228, 247) : RGB(255, 255, 255))
                : (sel ? THEMED_RGB(48, 56, 68) : THEMED_RGB(24, 27, 32));
            HBRUSH br = CreateSolidBrush(bg);
            FillRect(item.hDC, &item.rcItem, br);
            DeleteObject(br);
            if (sel) {
                HBRUSH edge = CreateSolidBrush(RGB(0, 122, 204));
                FrameRect(item.hDC, &item.rcItem, edge);
                DeleteObject(edge);
            }
            SetBkMode(item.hDC, TRANSPARENT);
            SetTextColor(item.hDC, prompt_text_color());
            HFONT oldf = reinterpret_cast<HFONT>(SelectObject(item.hDC, g_ui_font ? g_ui_font : GetStockObject(DEFAULT_GUI_FONT)));
            RECT tr = item.rcItem;
            tr.left += 8;
            tr.right -= 6;
            DrawTextW(item.hDC, st->recent[item.itemID].c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(item.hDC, oldf);
            return TRUE;
        }
        // Highlight "New" button with accent border just like default IDOK
        DRAWITEMSTRUCT copy = item;
        if (copy.CtlID == 201) copy.CtlID = IDOK;
        prompt_draw_button(copy);
        return TRUE;
    }
    case WM_COMMAND:
        if (!st) break;
        if (LOWORD(wp) == 205 && HIWORD(wp) == BN_CLICKED) {
            st->display_at_startup = IsDlgButtonChecked(w, 205) == BST_CHECKED;
            set_startup_dialogs_enabled(st->display_at_startup);
            return TRUE;
        }
        if (LOWORD(wp) == 204 && HIWORD(wp) == LBN_DBLCLK) {
            SendMessageW(w, WM_COMMAND, 203, 0);
            return TRUE;
        }
        if (LOWORD(wp) == 201) {
            st->action = QuickAction::NewFile;
            EndDialog(w, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == 202) {
            st->action = QuickAction::GoEmpty;
            EndDialog(w, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            st->action = QuickAction::None;
            EndDialog(w, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wp) == 203 || LOWORD(wp) == IDOK) {
            const LRESULT sel = SendDlgItemMessageW(w, 204, LB_GETCURSEL, 0, 0);
            if (sel != LB_ERR && static_cast<std::size_t>(sel) < st->recent.size()) {
                st->selected_file = st->recent[static_cast<std::size_t>(sel)];
                st->action = QuickAction::PreviousFile;
                EndDialog(w, IDOK);
            } else {
                st->action = QuickAction::NewFile;
                EndDialog(w, IDOK);
            }
            return TRUE;
        }
        break;
    }
    return FALSE;
}

} // namespace startupui

bool startup_dialogs_enabled() {
    DWORD val = 1;
    if (startupui::reg_read_dword(L"ShowStartupDialogs", val)) return val != 0;
    return true;
}

void set_startup_dialogs_enabled(bool enabled) {
    startupui::reg_write_dword(L"ShowStartupDialogs", enabled ? 1u : 0u);
}

void record_recent_file(const std::filesystem::path& path) {
    std::wstring norm = path.lexically_normal().wstring();
    if (norm.empty()) return;
    auto files = startupui::load_recent_files();
    files.erase(std::remove_if(files.begin(), files.end(), [&](const std::wstring& s) {
        return _wcsicmp(s.c_str(), norm.c_str()) == 0;
    }), files.end());
    files.insert(files.begin(), std::move(norm));
    if (files.size() > 16) files.resize(16);
    startupui::save_recent_files(files);
}

void show_about_dialog(HWND owner) {
    std::vector<BYTE> data(sizeof(DLGTEMPLATE), 0);
    {
        DLGTEMPLATE h{};
        h.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
        h.dwExtendedStyle = WS_EX_DLGMODALFRAME;
        h.cdit = 5;
        h.cx = 310;
        h.cy = 132;
        std::memcpy(data.data(), &h, sizeof(h));
    }
    prompt_word(data, 0); prompt_word(data, 0); prompt_string(data, L"About");
    prompt_word(data, 9); prompt_string(data, L"Segoe UI");
    auto add = [&](DWORD style, short x, short y, short cx, short cy, WORD id, WORD klass, const wchar_t* text) {
        while (data.size() & 3u) data.push_back(0);
        DLGITEMTEMPLATE item{}; item.style = WS_CHILD | WS_VISIBLE | style;
        item.x = x; item.y = y; item.cx = cx; item.cy = cy; item.id = id;
        const auto p = data.size(); data.resize(p + sizeof(item)); std::memcpy(data.data() + p, &item, sizeof(item));
        prompt_word(data, 0xffff); prompt_word(data, klass); prompt_string(data, text); prompt_word(data, 0);
    };
    add(SS_LEFT, 114, 18, 184, 14, 101, 0x0082, L"Caliper-Pro - The Interactive Disassembler");
    add(SS_LEFT, 114, 37, 184, 12, 102, 0x0082, L"Version 3.5 Windows x64");
    add(SS_LEFT | SS_NOTIFY, 114, 54, 184, 12, 103, 0x0082, L"https://caliper-pro.github.io/");
    add(SS_LEFT, 114, 71, 184, 12, 104, 0x0082, L"© 2026 Caliper-Pro");
    add(WS_TABSTOP | 0x0000000BL /* BS_OWNERDRAW */, 114, 93, 52, 16, IDOK, 0x0080, L"OK");

    startupui::AboutState state{};
    DialogBoxIndirectParamW(g_instance, reinterpret_cast<DLGTEMPLATE*>(data.data()), owner, startupui::about_proc, reinterpret_cast<LPARAM>(&state));
}

int run_quick_start_modal(HWND owner, HWND menu_owner, std::wstring& out_file) {
    out_file.clear();
    std::vector<BYTE> data(sizeof(DLGTEMPLATE), 0);
    {
        DLGTEMPLATE h{};
        h.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
        h.dwExtendedStyle = WS_EX_DLGMODALFRAME;
        h.cdit = 8;
        h.cx = 330;
        h.cy = 224;
        std::memcpy(data.data(), &h, sizeof(h));
    }
    prompt_word(data, 0); prompt_word(data, 0); prompt_string(data, L"Caliper-Pro: Quick Start");
    prompt_word(data, 9); prompt_string(data, L"Segoe UI");
    auto add = [&](DWORD style, short x, short y, short cx, short cy, WORD id, WORD klass, const wchar_t* text) {
        while (data.size() & 3u) data.push_back(0);
        DLGITEMTEMPLATE item{}; item.style = WS_CHILD | WS_VISIBLE | style;
        item.x = x; item.y = y; item.cx = cx; item.cy = cy; item.id = id;
        const auto p = data.size(); data.resize(p + sizeof(item)); std::memcpy(data.data() + p, &item, sizeof(item));
        prompt_word(data, 0xffff); prompt_word(data, klass); prompt_string(data, text); prompt_word(data, 0);
    };
    add(WS_TABSTOP | 0x0000000BL /* BS_OWNERDRAW */, 10, 12, 56, 16, 201, 0x0080, L"New");
    add(SS_LEFT, 74, 15, 165, 11, 301, 0x0082, L"Disassemble a new file");
    add(WS_TABSTOP | 0x0000000BL, 10, 34, 56, 16, 202, 0x0080, L"Go");
    add(SS_LEFT, 74, 37, 165, 11, 302, 0x0082, L"Work on your own");
    add(WS_TABSTOP | 0x0000000BL, 10, 56, 56, 16, 203, 0x0080, L"Previous");
    add(SS_LEFT, 74, 59, 165, 11, 303, 0x0082, L"Load the old disassembly");
    add(WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
        10, 80, 310, 116, 204, 0x0083, L"");
    add(BS_AUTOCHECKBOX | WS_TABSTOP, 10, 203, 140, 12, 205, 0x0080, L"Display at startup");

    startupui::QuickStartState state{};
    state.recent = startupui::load_recent_files();
    state.display_at_startup = startup_dialogs_enabled();
    DialogBoxIndirectParamW(g_instance, reinterpret_cast<DLGTEMPLATE*>(data.data()), owner, startupui::quick_start_proc, reinterpret_cast<LPARAM>(&state));
    set_startup_dialogs_enabled(state.display_at_startup);
    if (HMENU menu = menu_owner ? GetMenu(menu_owner) : nullptr) {
        CheckMenuItem(menu, ID_OPT_SHOW_STARTUP, MF_BYCOMMAND | (state.display_at_startup ? MF_CHECKED : MF_UNCHECKED));
    }

    if (state.action == startupui::QuickAction::GoEmpty) return 0;
    if (state.action == startupui::QuickAction::NewFile) return 1;
    if (state.action == startupui::QuickAction::PreviousFile && !state.selected_file.empty()) {
        out_file = std::move(state.selected_file);
        return 2;
    }
    return -1;
}

void run_quick_start(HWND owner) {
    std::wstring file;
    const int action = run_quick_start_modal(owner, owner, file);
    if (action == 1) {
        open_binary(owner);
    } else if (action == 2 && !file.empty()) {
        if (std::filesystem::exists(file)) {
            load_binary_path(owner, file);
        } else {
            MessageBoxW(owner, (L"Файл не найден:\r\n" + file).c_str(), L"Caliper-Pro: Quick Start", MB_ICONWARNING);
        }
    }
}
