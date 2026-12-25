// Off-screen rendering tests for CandidateWindow.
//
// The window is built without a TextService, drawn with paint() into a 32-bit
// memory DC, and the pixels are inspected. This needs no TSF session, no visible
// window and no DWM, so it also runs on CI. It guards the regressions that were
// only ever noticed by eye before: the header row not being drawn, and the theme
// colors (panel background, selection highlight) being ignored.

#include <windows.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "CandidateWindow.h"

namespace {

const COLORREF kSentinel = RGB(1, 2, 3);  // pre-fill: anything left like this was never painted

struct Theme {
    COLORREF panelBg, panelBorder, textPrimary, textSecondary, highlightBg, highlightBorder, highlightText;
};
// Same values as PIMEClient.cpp candidateThemeColors() "sepiadim" and "graphite".
const Theme kSepiaDim = { RGB(40, 37, 31), RGB(93, 86, 74), RGB(235, 226, 211), RGB(185, 173, 154),
                          RGB(109, 101, 71), RGB(149, 138, 99), RGB(248, 239, 217) };
const Theme kGraphite = { RGB(18, 20, 26), RGB(68, 74, 87), RGB(243, 245, 250), RGB(174, 181, 196),
                          RGB(65, 105, 215), RGB(111, 146, 235), RGB(237, 243, 255) };

struct Pixels {
    int width = 0;
    int height = 0;
    std::vector<COLORREF> px;  // row-major, top-down

    COLORREF at(int x, int y) const { return px[y * width + x]; }

    size_t count(COLORREF c, int y0 = 0, int y1 = -1) const {
        if (y1 < 0) y1 = height;
        size_t n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < width; ++x)
                if (at(x, y) == c) ++n;
        return n;
    }

    // pixels in rows [y0, y1) that are none of the given colors (i.e. text/glyphs)
    size_t countOther(std::initializer_list<COLORREF> known, int y0, int y1) const {
        size_t n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < width; ++x) {
                COLORREF c = at(x, y);
                bool isKnown = false;
                for (COLORREF k : known) isKnown = isKnown || c == k;
                if (!isKnown) ++n;
            }
        return n;
    }

    COLORREF dominant() const {
        std::map<COLORREF, size_t> histogram;
        for (COLORREF c : px) ++histogram[c];
        COLORREF best = 0;
        size_t bestCount = 0;
        for (auto& kv : histogram)
            if (kv.second > bestCount) { best = kv.first; bestCount = kv.second; }
        return best;
    }
};

struct ReleaseWindow {
    void operator()(Ime::CandidateWindow* window) const { window->Release(); }
};
using WindowPtr = std::unique_ptr<Ime::CandidateWindow, ReleaseWindow>;

class CandidateWindowRenderTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        Ime::Window::registerClass(::GetModuleHandleW(NULL));
        font_ = ::CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                              DEFAULT_PITCH, L"Microsoft JhengHei");
    }
    static void TearDownTestSuite() { ::DeleteObject(font_); }

    // A candidate window like the one 大易 shows: 6 per row, first candidate selected.
    WindowPtr makeWindow(const Theme& theme, const std::wstring& header, const std::wstring& pageInfo) {
        WindowPtr window(new Ime::CandidateWindow(nullptr, nullptr));
        window->setFont(font_);
        window->setCandPerRow(6);
        window->setTheme(theme.panelBg, theme.panelBorder, theme.textPrimary, theme.textSecondary,
                         theme.highlightBg, theme.highlightBorder, theme.highlightText);
        window->setSpacing(6, 4, 6);
        const wchar_t* items[] = { L"人", L"入", L"八", L"乂", L"亼", L"仌" };
        const wchar_t keys[] = L"123456";
        for (int i = 0; i < 6; ++i)
            window->add(items[i], keys[i]);
        window->setHeader(header);
        window->setPageInfo(pageInfo);
        window->recalculateSize();
        window->setCurrentSel(0);
        return window;
    }

    static Pixels render(Ime::CandidateWindow& window) {
        RECT rc;
        ::GetClientRect(window.hwnd(), &rc);
        Pixels out;
        out.width = rc.right - rc.left;
        out.height = rc.bottom - rc.top;
        if (out.width <= 0 || out.height <= 0)
            return out;

        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = out.width;
        bi.bmiHeader.biHeight = -out.height;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = ::GetDC(NULL);
        HDC mem = ::CreateCompatibleDC(screen);
        HBITMAP dib = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        HGDIOBJ oldBitmap = ::SelectObject(mem, dib);

        HBRUSH sentinel = ::CreateSolidBrush(kSentinel);
        ::FillRect(mem, &rc, sentinel);
        ::DeleteObject(sentinel);

        window.paint(mem, rc);
        ::GdiFlush();

        const DWORD* p = static_cast<const DWORD*>(bits);
        out.px.resize(static_cast<size_t>(out.width) * out.height);
        for (size_t i = 0; i < out.px.size(); ++i)  // DIB pixels are 0x00RRGGBB
            out.px[i] = RGB((p[i] >> 16) & 0xff, (p[i] >> 8) & 0xff, p[i] & 0xff);

        ::SelectObject(mem, oldBitmap);
        ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(NULL, screen);
        return out;
    }

    static HFONT font_;
};

HFONT CandidateWindowRenderTest::font_ = NULL;

TEST_F(CandidateWindowRenderTest, ModernStyleFillsPanelWithThemeBackground) {
    for (const Theme* theme : { &kSepiaDim, &kGraphite }) {
        auto window = makeWindow(*theme, L"大易 人", L"1/1");
        Pixels px = render(*window);
        ASSERT_GT(px.width, 0);
        ASSERT_GT(px.height, 0);
        EXPECT_EQ(px.dominant(), theme->panelBg) << "panel background is not the theme color";
        // Only the rounded corners may stay unpainted.
        EXPECT_LT(px.count(kSentinel), px.px.size() / 20);
    }
}

// The selected candidate's background is a tint of the panel toward the theme's
// highlight color (CandidateWindow blends them), so look for pixels whose every
// channel lies between the two - and none when there is no selection cursor.
static bool tintBetween(COLORREF c, COLORREF from, COLORREF to) {
    if (c == from)
        return false;
    auto within = [](int v, int a, int b) { return v >= std::min(a, b) && v <= std::max(a, b); };
    return within(GetRValue(c), GetRValue(from), GetRValue(to)) &&
           within(GetGValue(c), GetGValue(from), GetGValue(to)) &&
           within(GetBValue(c), GetBValue(from), GetBValue(to));
}

TEST_F(CandidateWindowRenderTest, ModernStyleHighlightsCurrentSelectionWithThemeColor) {
    auto selected = makeWindow(kSepiaDim, L"大易 人", L"1/1");
    auto noCursor = makeWindow(kSepiaDim, L"大易 人", L"1/1");
    noCursor->setUseCursor(false);
    Pixels a = render(*selected);
    Pixels b = render(*noCursor);
    ASSERT_EQ(a.width, b.width);
    ASSERT_EQ(a.height, b.height);
    // Pixels that only differ because of the selection, and now show the tint:
    // that is the highlighted item's background. (Other elements such as the
    // header badge use tints too, so compare the two renders instead of counting.)
    size_t highlightPixels = 0;
    for (size_t i = 0; i < a.px.size(); ++i)
        if (a.px[i] != b.px[i] && tintBetween(a.px[i], kSepiaDim.panelBg, kSepiaDim.highlightBg))
            ++highlightPixels;
    EXPECT_GT(highlightPixels, 200u) << "selecting a candidate did not draw a highlight in the theme color";
    // and another theme's colors must not leak in
    // (exact colors only: the two themes' tint ranges overlap)
    EXPECT_EQ(a.count(kGraphite.panelBg), 0u);
    EXPECT_EQ(a.count(kGraphite.highlightBg), 0u);
}

TEST_F(CandidateWindowRenderTest, HeaderRowIsDrawnAboveTheCandidates) {
    auto withHeader = makeWindow(kSepiaDim, L"大易 人", L"1/1");
    auto withoutHeader = makeWindow(kSepiaDim, L"", L"");
    Pixels a = render(*withHeader);
    Pixels b = render(*withoutHeader);
    ASSERT_GT(a.height, 0);
    ASSERT_GT(b.height, 0);
    const int headerBand = a.height - b.height;
    ASSERT_GT(headerBand, 8) << "setting a header did not add a header row";
    // The extra band at the top must actually contain the header text (glyph
    // pixels that are neither background, border nor unpainted).
    EXPECT_GT(a.countOther({ kSepiaDim.panelBg, kSepiaDim.panelBorder, kSentinel }, 2, headerBand - 1), 20u)
        << "header row is present but empty";
    // Same width rules either way, so the header must not squeeze the candidates.
    EXPECT_GE(a.width, b.width);
}


// --- Windows high-contrast themes -------------------------------------------

struct SystemColors {
    COLORREF window = ::GetSysColor(COLOR_WINDOW);
    COLORREF windowText = ::GetSysColor(COLOR_WINDOWTEXT);
    COLORREF highlight = ::GetSysColor(COLOR_HIGHLIGHT);
    COLORREF highlightText = ::GetSysColor(COLOR_HIGHLIGHTTEXT);
};

// In high contrast every pixel must be one of the four system colors the user
// chose (or a corner the rounded region leaves unpainted): no theme color, no
// tint, no blend - whatever key / header / message style is configured.
TEST_F(CandidateWindowRenderTest, HighContrastPaintsOnlySystemColors) {
    SystemColors sys;
    for (int keyStyle = Ime::CandidateWindow::KeyStyleKeycap; keyStyle <= Ime::CandidateWindow::KeyStyleWordAnchor; ++keyStyle) {
        for (int headerStyle = Ime::CandidateWindow::HeaderLabelPlain; headerStyle <= Ime::CandidateWindow::HeaderLabelUnderline; ++headerStyle) {
            auto window = makeWindow(kSepiaDim, L"大易 人", L"1/2");
            window->setKeyStyle(keyStyle);
            window->setHeaderLabelStyle(headerStyle);
            window->setHighContrast(true);
            ASSERT_TRUE(window->highContrast());
            Pixels px = render(*window);
            ASSERT_GT(px.width, 0);
            size_t foreign = px.countOther({ sys.window, sys.windowText, sys.highlight, sys.highlightText, kSentinel }, 0, px.height);
            EXPECT_EQ(foreign, 0u) << "key style " << keyStyle << ", header style " << headerStyle
                                   << ": colors other than the system's were painted";
            EXPECT_EQ(px.dominant(), sys.window);
            // the selected candidate sits on the system highlight
            EXPECT_GT(px.count(sys.highlight), 200u) << "key style " << keyStyle;
            // and the text is drawn (window text on window, at least the other candidates)
            EXPECT_GT(px.count(sys.windowText), 50u) << "key style " << keyStyle;
        }
    }
}

TEST_F(CandidateWindowRenderTest, HighContrastMessageUsesSystemColors) {
    SystemColors sys;
    for (int messageStyle = Ime::CandidateWindow::MessageStyleBadge; messageStyle <= Ime::CandidateWindow::MessageStyleDot; ++messageStyle) {
        auto window = makeWindow(kGraphite, L"大易 人", L"");
        window->setMessageStyle(messageStyle);
        window->setMessage(L"正在載入輸入法碼表");
        window->setHighContrast(true);
        Pixels px = render(*window);
        ASSERT_GT(px.width, 0);
        EXPECT_EQ(px.countOther({ sys.window, sys.windowText, sys.highlight, sys.highlightText, kSentinel }, 0, px.height), 0u)
            << "message style " << messageStyle;
        EXPECT_GT(px.count(sys.windowText), 50u) << "message text missing, style " << messageStyle;
    }
}

TEST_F(CandidateWindowRenderTest, LeavingHighContrastRestoresTheTheme) {
    auto window = makeWindow(kSepiaDim, L"大易 人", L"1/1");
    window->setHighContrast(true);
    Pixels hc = render(*window);
    EXPECT_EQ(hc.count(kSepiaDim.panelBg), 0u);
    window->setHighContrast(false);
    Pixels themed = render(*window);
    EXPECT_EQ(themed.dominant(), kSepiaDim.panelBg);
    // a theme set while high contrast is on is kept for later, not painted
    window->setHighContrast(true);
    window->setTheme(kGraphite.panelBg, kGraphite.panelBorder, kGraphite.textPrimary, kGraphite.textSecondary,
                     kGraphite.highlightBg, kGraphite.highlightBorder, kGraphite.highlightText);
    EXPECT_EQ(render(*window).count(kGraphite.panelBg), 0u);
    window->setHighContrast(false);
    EXPECT_EQ(render(*window).dominant(), kGraphite.panelBg);
}

// The window follows the system setting it reads on creation.
TEST_F(CandidateWindowRenderTest, HighContrastFollowsSystemSetting) {
    HIGHCONTRASTW hc = {};
    hc.cbSize = sizeof(hc);
    ASSERT_TRUE(::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0));
    auto window = makeWindow(kSepiaDim, L"", L"");
    EXPECT_EQ(window->highContrast(), (hc.dwFlags & HCF_HIGHCONTRASTON) != 0);
}

// Width of a word-first window like 大易's, 6 per row, with these candidates.
static int listWidth(HFONT font, int minCellChars, std::initializer_list<const wchar_t*> items,
                     int maxWidth = 0) {
    WindowPtr window(new Ime::CandidateWindow(nullptr, nullptr));
    window->setFont(font);
    window->setCandPerRow(6);
    window->setSpacing(6, 4, 6);
    window->setKeyStyle(Ime::CandidateWindow::KeyStyleWordFirst);
    window->setMinCellChars(minCellChars);
    if (maxWidth > 0)
        window->setMaxWidth(true, maxWidth);
    const wchar_t keys[] = L"-'[]\\/";
    int i = 0;
    for (const wchar_t* item : items)
        window->add(item, keys[i++]);
    window->setHeader(L"大易");
    window->recalculateSize();
    RECT rc;
    ::GetClientRect(window->hwnd(), &rc);
    return rc.right - rc.left;
}

// A short list is as wide as a full one: the window does not jump between
// 3 and 6 candidates.
double contrast(COLORREF a, COLORREF b) {
    auto luminance = [](COLORREF c) {
        auto channel = [](int v) {
            double x = v / 255.0;
            return x <= 0.03928 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(GetRValue(c)) + 0.7152 * channel(GetGValue(c)) + 0.0722 * channel(GetBValue(c));
    };
    double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// Same values as PIMEClient.cpp's light system theme.
const Theme kLight = { RGB(247, 249, 252), RGB(203, 211, 223), RGB(28, 35, 48), RGB(101, 113, 135),
                       RGB(37, 99, 235), RGB(37, 99, 235), RGB(255, 255, 255) };

// The hint of what to do is at the end of a message ("... press Ctrl+Del"): it
// must not be cut off when the message is wider than the window may get.
TEST_F(CandidateWindowRenderTest, LongMessageWrapsInsteadOfBeingCutOff) {
    for (int style = Ime::CandidateWindow::MessageStyleBadge; style <= Ime::CandidateWindow::MessageStyleDot; ++style) {
        SCOPED_TRACE(style);
        WindowPtr window = makeWindow(kSepiaDim, L"新酷音", L"");
        window->setMessageStyle(style);
        window->setMaxWidth(true, 320);
        window->setMessage(L"短訊息");
        Pixels one = render(*window);
        window->setMessage(L"「今天好」是自訂詞，無法再降低詞頻；要刪除請按 Ctrl+Del");
        Pixels two = render(*window);
        EXPECT_LE(two.width, 320);
        EXPECT_GE(two.height, one.height + 14);
        // text in the last line too, clear of the bottom edge
        EXPECT_GT(two.countOther({ two.at(two.width / 2, two.height - 8), kSepiaDim.panelBg }, two.height - 26, two.height - 10), 40u);
        EXPECT_EQ(two.count(kSentinel), one.count(kSentinel));  // only the rounded corners
        window->setMessage(L"短訊息");
        EXPECT_EQ(render(*window).height, one.height);
    }
}

TEST_F(CandidateWindowRenderTest, WordFirstKeysAreReadableInEveryTheme) {
    for (const Theme& theme : { kLight, kSepiaDim, kGraphite }) {
        WindowPtr window = makeWindow(theme, L"", L"");
        window->setKeyStyle(Ime::CandidateWindow::KeyStyleWordFirst);
        window->setUseCursor(false);
        window->recalculateSize();
        Pixels p = render(*window);
        std::map<COLORREF, size_t> inks;
        for (int y = 3; y < p.height - 3; ++y)
            for (int x = 3; x < p.width - 3; ++x)
                if (p.at(x, y) != theme.panelBg && p.at(x, y) != theme.panelBorder) ++inks[p.at(x, y)];
        EXPECT_GE(inks.size(), 2u);  // the candidates and their keys
        for (auto& ink : inks)
            EXPECT_GE(contrast(ink.first, theme.panelBg), 4.5) << std::hex << ink.first;
    }
}

TEST_F(CandidateWindowRenderTest, ItemAtFindsTheClickedCandidate) {
    WindowPtr window = makeWindow(kSepiaDim, L"大易", L"1/2");
    window->setCandPerRow(3);  // two rows
    window->recalculateSize();
    Pixels p = render(*window);
    EXPECT_EQ(window->itemAt({ 10, 3 }), -1);  // the header
    EXPECT_EQ(window->itemAt({ p.width - 1, p.height - 1 }), -1);
    std::vector<int> seen;
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x) {
            int item = window->itemAt({ x, y });
            if (item >= 0 && std::find(seen.begin(), seen.end(), item) == seen.end()) seen.push_back(item);
        }
    EXPECT_EQ(seen, (std::vector<int>{ 0, 1, 2, 3, 4, 5 }));  // row by row, left to right
    window->setMessage(L"訊息");  // shown instead of the candidates
    EXPECT_EQ(window->itemAt({ p.width / 2, p.height / 2 }), -1);
}

TEST_F(CandidateWindowRenderTest, MinCellCharsKeepsTheWidthOfAFullRow) {
    int full = listWidth(font_, 1, { L"樣", L"麼", L"裡", L"就", L"般", L"兒" });
    EXPECT_EQ(listWidth(font_, 1, { L"可", L"事", L"哥" }), full);
    EXPECT_EQ(listWidth(font_, 1, { L"可" }), full);
    // the old layout shrinks
    EXPECT_LT(listWidth(font_, 0, { L"可", L"事", L"哥" }), full);
    // two characters per cell is wider still
    EXPECT_GT(listWidth(font_, 2, { L"可" }), full);
}

// A long candidate widens only its own column.
TEST_F(CandidateWindowRenderTest, MinCellCharsWidensOnlyTheLongCandidatesColumn) {
    int full = listWidth(font_, 1, { L"否", L"以", L"非", L"故", L"非", L"是" });
    int oneLong = listWidth(font_, 1, { L"否", L"以", L"非", L"故", L"非曲直", L"是" });
    int twoLong = listWidth(font_, 1, { L"否", L"以", L"非", L"故", L"非曲直", L"是非非" });
    EXPECT_GT(oneLong, full);
    EXPECT_EQ(twoLong - oneLong, oneLong - full);
    // every column used to widen
    int uniform = listWidth(font_, 0, { L"否", L"以", L"非", L"故", L"非曲直", L"是非非" });
    EXPECT_GT(uniform, twoLong);
}

// Over the maximum width a column moves to the next row.
TEST_F(CandidateWindowRenderTest, MinCellCharsWrapsAtTheMaximumWidth) {
    int full = listWidth(font_, 1, { L"否", L"以", L"非", L"故", L"非曲直", L"是非非" });
    int capped = listWidth(font_, 1, { L"否", L"以", L"非", L"故", L"非曲直", L"是非非" }, full - 1);
    EXPECT_LT(capped, full);
}

}  // namespace
