// Plain Win32 manager window, for Windows 7/8 or when the WinUI manager is not there.
// Included by dpitray.c.

enum { C_GROUPS = 100, C_HOSTS, C_RECENT, C_GNAME, C_GNEW, C_GREN, C_GDEL, C_HNAME, C_HADD, C_HDEL,
       C_RDOM, C_REXACT, C_RCLEAR, C_STATUS, C_POWER };

static HWND LvG, LvH, LvR, EdG, EdH;
static HFONT Font; static int Dpi = 96;
static int Sel; static BOOL Filling;

#define S(v) MulDiv(v, Dpi, 96)

static HWND Ctl(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), Ui, (HMENU)(INT_PTR)id, 0, 0);
    SendMessageW(c, WM_SETFONT, (WPARAM)Font, FALSE);
    return c;
}
static HWND Btn(const WCHAR *t, int x, int y, int w, int id) { return Ctl(L"BUTTON", t, WS_TABSTOP, x, y, w, 26, id); }

static void Column(HWND lv, int i, const WCHAR *name, int w) {
    LVCOLUMNW c = { LVCF_TEXT | LVCF_WIDTH };
    c.pszText = (WCHAR *)name; c.cx = S(w);
    SendMessageW(lv, LVM_INSERTCOLUMNW, i, (LPARAM)&c);
}
static HWND List(int x, int y, int w, int h, int id, BOOL checks) {
    HWND l = Ctl(WC_LISTVIEWW, L"", WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, x, y, w, h, id);
    SendMessageW(l, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | (checks ? LVS_EX_CHECKBOXES : 0));
    return l;
}
static void Row(HWND lv, int i, const WCHAR *text) {
    LVITEMW it = { LVIF_TEXT };
    it.iItem = i; it.pszText = (WCHAR *)text;
    SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
}
static void Cell(HWND lv, int i, int col, const WCHAR *text) {
    LVITEMW it = {0};
    it.iSubItem = col; it.pszText = (WCHAR *)text;
    SendMessageW(lv, LVM_SETITEMTEXTW, i, (LPARAM)&it);
}
static void Check(HWND lv, int i, BOOL on) {
    LVITEMW it = {0};
    it.stateMask = LVIS_STATEIMAGEMASK; it.state = INDEXTOSTATEIMAGEMASK(on ? 2 : 1);
    SendMessageW(lv, LVM_SETITEMSTATE, i, (LPARAM)&it);
}
static int Selected(HWND lv) { return (int)SendMessageW(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED); }
static void Select(HWND lv, int i) {
    LVITEMW it = {0};
    it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(lv, LVM_SETITEMSTATE, i, (LPARAM)&it);
}
static void RowText(HWND lv, int i, WCHAR *out) {
    LVITEMW it = {0}; it.pszText = out; it.cchTextMax = HOSTLEN;
    out[0] = 0;
    SendMessageW(lv, LVM_GETITEMTEXTW, i, (LPARAM)&it);
}

static void FillRecent(void) {
    if (!Ui) return;
    BOOL was = Filling; Filling = TRUE;
    WCHAR keep[HOSTLEN] = L"";
    int sel = Selected(LvR);
    if (sel >= 0) RowText(LvR, sel, keep);
    int top = (int)SendMessageW(LvR, LVM_GETTOPINDEX, 0, 0);
    SendMessageW(LvR, WM_SETREDRAW, FALSE, 0);
    SendMessageW(LvR, LVM_DELETEALLITEMS, 0, 0);
    for (int i = 0; i < nR; i++) {
        WCHAR n[16];
        Row(LvR, i, R[i].host); Cell(LvR, i, 1, R[i].proc);
        wsprintfW(n, L"%d", R[i].count); Cell(LvR, i, 2, n);
        Cell(LvR, i, 3, Listed(R[i].host) ? L"yes" : L"");
        if (!lstrcmpW(keep, R[i].host)) Select(LvR, i);
    }
    if (top > 0 && nR) {   // keep the scroll position while rows update
        RECT rc = { LVIR_BOUNDS };
        SendMessageW(LvR, LVM_GETITEMRECT, 0, (LPARAM)&rc);
        SendMessageW(LvR, LVM_SCROLL, 0, (LPARAM)top * (rc.bottom - rc.top));
    }
    SendMessageW(LvR, WM_SETREDRAW, TRUE, 0);
    Filling = was;
}

static void FillHosts(void) {
    BOOL was = Filling; Filling = TRUE;
    SendMessageW(LvH, LVM_DELETEALLITEMS, 0, 0);
    if (nG) for (int i = 0; i < G[Sel].n; i++) { Row(LvH, i, G[Sel].h[i].name); Check(LvH, i, G[Sel].h[i].on); }
    Filling = was;
}

static void FillUi(void) {
    if (!Ui || Filling) return;
    Filling = TRUE;
    if (Sel >= nG) Sel = nG - 1;
    if (Sel < 0) Sel = 0;
    int hs = Selected(LvH);
    SendMessageW(LvG, LVM_DELETEALLITEMS, 0, 0);
    for (int g = 0; g < nG; g++) { Row(LvG, g, G[g].name); Check(LvG, g, G[g].on); }
    if (nG) Select(LvG, Sel);
    FillHosts();
    if (hs >= 0) Select(LvH, hs);
    SetDlgItemTextW(Ui, C_STATUS, Child ? L"GoodbyeDPI is ON" : L"GoodbyeDPI is OFF");
    SetDlgItemTextW(Ui, C_POWER, Child ? L"Turn off" : L"Turn on");
    Filling = FALSE;
    FillRecent();
}

static void TypedHost(void) {
    WCHAR t[1024], h[HOSTLEN];
    int n = GetWindowTextW(EdH, t, 1024);
    if (!n) return;
    if (!nG) AddGroup(L"Default", TRUE);
    if (!Normalize(t, n, h, TRUE)) { MessageBoxW(Ui, L"That is not a hostname or URL.", APP, MB_ICONWARNING); return; }
    AddHost(Sel, h, TRUE);
    SetWindowTextW(EdH, L"");
    Apply();
}

static void GroupName(BOOL rename) {
    WCHAR t[64];
    if (!GetWindowTextW(EdG, t, 64)) { SetFocus(EdG); return; }
    CleanName(t);
    if (rename && nG) {
        int other = FindGroup(t);
        if (other >= 0 && other != Sel) return;
        lstrcpyW(G[Sel].name, t);
    } else { int g = AddGroup(t, TRUE); if (g >= 0) Sel = g; }
    SetWindowTextW(EdG, L"");
    Apply();
}

// The recent list can move under the cursor, so find the selected row by its text.
static void AddSelectedRecent(BOOL exact) {
    int i = Selected(LvR);
    if (i < 0) return;
    WCHAR h[HOSTLEN];
    RowText(LvR, i, h);
    if (!h[0]) return;
    if (!nG) AddGroup(L"Default", TRUE);
    AddHost(Sel, exact ? h : BaseDomain(h), TRUE);
    Apply();
}

static void RemoveSelectedHost(void) {
    int i = Selected(LvH);
    if (i >= 0 && nG && i < G[Sel].n) { DelHost(Sel, i); Apply(); }
}

static LRESULT CALLBACK UiProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK:
            if (GetFocus() == EdH) TypedHost();
            else if (GetFocus() == EdG) GroupName(FALSE);
            break;
        case IDCANCEL: DestroyWindow(w); break;
        case C_POWER: Toggle(); break;
        case C_GNEW: GroupName(FALSE); break;
        case C_GREN: GroupName(TRUE); break;
        case C_GDEL:
            if (nG && MessageBoxW(w, L"Delete the selected group and its hosts?", APP, MB_YESNO | MB_ICONQUESTION) == IDYES) {
                DelGroup(Sel); Apply();
            }
            break;
        case C_HADD: TypedHost(); break;
        case C_HDEL: RemoveSelectedHost(); break;
        case C_RDOM: AddSelectedRecent(FALSE); break;
        case C_REXACT: AddSelectedRecent(TRUE); break;
        case C_RCLEAR: nR = 0; Refresh(); break;
        }
        return 0;
    case WM_NOTIFY: {
        NMLISTVIEW *n = (NMLISTVIEW *)lp;
        if (Filling) return 0;
        if (n->hdr.code == LVN_ITEMCHANGED && n->iItem >= 0 && (n->uChanged & LVIF_STATE)) {
            UINT now = (n->uNewState & LVIS_STATEIMAGEMASK) >> 12, was = (n->uOldState & LVIS_STATEIMAGEMASK) >> 12;
            if (now && was && now != was) {
                if (n->hdr.hwndFrom == LvG && n->iItem < nG) G[n->iItem].on = now == 2;
                else if (n->hdr.hwndFrom == LvH && nG && n->iItem < G[Sel].n) G[Sel].h[n->iItem].on = now == 2;
                Filling = TRUE;      // do not rebuild the list from inside its own notification
                Apply();
                Filling = FALSE;
            }
            if (n->hdr.hwndFrom == LvG && (n->uNewState & LVIS_SELECTED) && !(n->uOldState & LVIS_SELECTED) && n->iItem != Sel) {
                Sel = n->iItem;
                FillHosts();
            }
        } else if (n->hdr.code == LVN_KEYDOWN && n->hdr.hwndFrom == LvH && ((NMLVKEYDOWN *)lp)->wVKey == VK_DELETE) {
            RemoveSelectedHost();
        } else if (n->hdr.code == NM_DBLCLK && n->hdr.hwndFrom == LvR) {
            AddSelectedRecent(FALSE);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_DESTROY:
        Ui = 0; DeleteObject(Font);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void ShowClassic(void) {
    if (Ui) { ShowWindow(Ui, SW_RESTORE); SetForegroundWindow(Ui); return; }
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    Ui = CreateWindowExW(WS_EX_CONTROLPARENT, APP L"Ui", L"DpiTray - host lists", style, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, 0, 0, GetModuleHandleW(0), 0);
    if (!Ui) return;
    HDC dc = GetDC(0); Dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(0, dc);
    NONCLIENTMETRICSW nm = { sizeof nm };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0);
    Font = CreateFontIndirectW(&nm.lfMessageFont);
    RECT r = { 0, 0, S(940), S(500) };
    AdjustWindowRectEx(&r, style, FALSE, WS_EX_CONTROLPARENT);
    SetWindowPos(Ui, 0, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
    SendMessageW(Ui, WM_SETICON, ICON_SMALL, (LPARAM)IcoOn);

    Ctl(L"STATIC", L"", 0, 12, 14, 200, 20, C_STATUS);
    Btn(L"Turn on", 216, 9, 90, C_POWER);

    Ctl(L"STATIC", L"Groups (tick = on)", 0, 12, 46, 180, 18, 0);
    LvG = List(12, 66, 180, 332, C_GROUPS, TRUE);
    Column(LvG, 0, L"Group", 155);
    EdG = Ctl(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 12, 406, 180, 24, C_GNAME);
    SendMessageW(EdG, EM_SETCUEBANNER, TRUE, (LPARAM)L"Group name");
    Btn(L"New", 12, 436, 56, C_GNEW); Btn(L"Rename", 74, 436, 64, C_GREN); Btn(L"Delete", 144, 436, 48, C_GDEL);

    Ctl(L"STATIC", L"Hosts in group (subdomains included)", 0, 204, 46, 270, 18, 0);
    LvH = List(204, 66, 270, 332, C_HOSTS, TRUE);
    Column(LvH, 0, L"Host", 245);
    EdH = Ctl(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 204, 406, 270, 24, C_HNAME);
    SendMessageW(EdH, EM_SETCUEBANNER, TRUE, (LPARAM)L"Type or paste host / URL, then Enter");
    Btn(L"Add", 204, 436, 80, C_HADD); Btn(L"Remove (Del)", 290, 436, 110, C_HDEL);

    Ctl(L"STATIC", L"Connecting now (double-click to add)", 0, 486, 46, 440, 18, 0);
    LvR = List(486, 66, 442, 364, C_RECENT, FALSE);
    Column(LvR, 0, L"Host", 205); Column(LvR, 1, L"Program", 120); Column(LvR, 2, L"Hits", 40); Column(LvR, 3, L"In list", 52);
    Btn(L"Add domain", 486, 436, 110, C_RDOM); Btn(L"Add exact host", 602, 436, 120, C_REXACT); Btn(L"Clear", 728, 436, 70, C_RCLEAR);
    if (!EtwThread) Ctl(L"STATIC", L"Connection monitor unavailable.", 0, 486, 470, 440, 18, 0);

    FillUi();
    ShowWindow(Ui, SW_SHOW); SetForegroundWindow(Ui); SetFocus(EdH);
}
