#include "platform/system_ui.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>

#include <ole2.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "platform/pads_win32.h"
#include "platform/window.h"

namespace platform
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr const wchar_t* kSystemClass = L"denut_system";
constexpr COLORREF kBackColor = RGB(28, 30, 36);
constexpr COLORREF kPanelColor = RGB(46, 49, 58);
constexpr COLORREF kAccentColor = RGB(230, 150, 40);
constexpr COLORREF kTextColor = RGB(240, 240, 240);
constexpr COLORREF kDimColor = RGB(160, 164, 172);

constexpr uint32_t kTop = 1; // XNOTIFYUI_POS
constexpr uint32_t kBottom = 2;
constexpr uint32_t kLeft = 4;
constexpr uint32_t kRight = 8;

constexpr UINT_PTR kPadTimer = 1;
constexpr UINT kPadTimerMs = 15;
constexpr int kStaleKeystrokes = 64;

std::wstring Wide(const std::u16string& text)
{
    return std::wstring(text.begin(), text.end());
}

std::wstring WidePath(const std::string& path)
{
    const int length = ::MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring wide(static_cast<size_t>(length), L'\0');
    ::MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, wide.data(), length);
    wide.pop_back();
    return wide;
}

// COM for the calling thread while it's in scope.
class ComScope
{
public:
    ComScope() : result(::CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
    }
    ~ComScope()
    {
        if (SUCCEEDED(result))
            ::CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    const HRESULT result;
};

// The image as size x size pixels over the background, at a strength of up to 255; empty when it can't be read.
std::vector<uint32_t> ReadPicture(const std::string& path, int size, COLORREF background, uint32_t strength)
{
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IWICBitmapScaler> scaler;
    const auto edge = static_cast<UINT>(size);
    std::vector<uint32_t> pixels(static_cast<size_t>(edge) * edge);
    const auto stride = static_cast<UINT>(edge * sizeof(uint32_t));
    const auto bytes = static_cast<UINT>(pixels.size() * sizeof(uint32_t));
    if (path.empty() ||
        FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(WidePath(path).c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(converter.Get(), edge, edge, WICBitmapInterpolationModeFant)) ||
        FAILED(scaler->CopyPixels(nullptr, stride, bytes, reinterpret_cast<BYTE*>(pixels.data()))))
        return {};

    const uint32_t under[3] = {GetBValue(background), GetGValue(background), GetRValue(background)};
    for (uint32_t& pixel : pixels)
    {
        const uint32_t cover = (pixel >> 24) * strength / 255;
        uint32_t mixed = 0;
        for (uint32_t i = 0; i < 3; ++i)
        {
            const uint32_t channel = (pixel >> (8 * i) & 0xFF) * strength / 255 + under[i] * (255 - cover) / 255;
            mixed |= std::min(channel, 255u) << (8 * i);
        }
        pixel = mixed;
    }
    return pixels;
}

void DrawPicture(HDC dc, int x, int y, int size, const std::vector<uint32_t>& pixels)
{
    if (pixels.empty())
        return;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = size;
    info.bmiHeader.biHeight = -size; // top row first
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    ::StretchDIBits(dc, x, y, size, size, 0, 0, size, size, pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
}

void FillArea(HDC dc, const RECT& area, COLORREF color)
{
    ::SetDCBrushColor(dc, color);
    ::FillRect(dc, &area, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
}

void DrawLine(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT area, UINT format)
{
    ::SelectObject(dc, font);
    ::SetTextColor(dc, color);
    ::DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, format | DT_NOPREFIX);
}

// One of these windows, made, run and destroyed on the same thread.
class SystemWindow
{
public:
    SystemWindow()
        : owner(static_cast<HWND>(GameWindow())), dpi(owner ? ::GetDpiForWindow(owner) : ::GetDpiForSystem()),
          font(MakeFont(17, FW_NORMAL)), boldFont(MakeFont(18, FW_SEMIBOLD)), smallFont(MakeFont(14, FW_NORMAL))
    {
    }
    virtual ~SystemWindow()
    {
        if (window)
            ::DestroyWindow(window);
        for (const HFONT made : {font, boldFont, smallFont})
            ::DeleteObject(made);
    }
    SystemWindow(const SystemWindow&) = delete;
    SystemWindow& operator=(const SystemWindow&) = delete;

    void Run() // until it's closed
    {
        MSG message{};
        while (window && ::GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            if (message.message == WM_KEYDOWN && OnKey(message.wParam))
                continue;
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    }

protected:
    int Scale(int units) const { return ::MulDiv(units, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI); }

    // The size is the inside's, and the position XNOTIFYUI_POS bits within the game's window.
    bool Create(const std::wstring& title, DWORD style, DWORD extended, int width, int height, uint32_t position)
    {
        static std::once_flag s_registered;
        std::call_once(s_registered, [] {
            WNDCLASSEXW description{};
            description.cbSize = sizeof(description);
            description.lpfnWndProc = Procedure;
            description.hInstance = ::GetModuleHandleW(nullptr);
            description.hCursor = ::LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
            description.lpszClassName = kSystemClass;
            ::RegisterClassExW(&description);
        });
        RECT size{0, 0, width, height};
        ::AdjustWindowRectExForDpi(&size, style, FALSE, extended, dpi);
        const int fullWidth = size.right - size.left;
        const int fullHeight = size.bottom - size.top;
        const RECT around = Surroundings();
        const int marginX = (around.right - around.left) / 20;
        const int marginY = (around.bottom - around.top) / 20;
        int x = (around.left + around.right - fullWidth) / 2;
        int y = (around.top + around.bottom - fullHeight) / 2;
        if (position & kLeft)
            x = around.left + marginX;
        else if (position & kRight)
            x = around.right - marginX - fullWidth;
        if (position & kTop)
            y = around.top + marginY;
        else if (position & kBottom)
            y = around.bottom - marginY - fullHeight;
        ::CreateWindowExW(extended, kSystemClass, title.c_str(), style, x, y, fullWidth, fullHeight, owner, nullptr,
                          ::GetModuleHandleW(nullptr), this);
        return window != nullptr;
    }

    // For the ones the player works with: brings it up and reads the pads.
    void Activate()
    {
        XINPUT_KEYSTROKE stale{};
        for (int i = 0; i < kStaleKeystrokes; ++i)
        {
            if (pads::GetKeystroke(XUSER_INDEX_ANY, &stale) != ERROR_SUCCESS)
                break;
        }
        ::ShowWindow(window, SW_SHOW);
        ::SetForegroundWindow(window);
        ::SetFocus(window);
        ::SetTimer(window, kPadTimer, kPadTimerMs, nullptr);
    }

    void Close()
    {
        if (window)
            ::DestroyWindow(window);
    }

    void Redraw() { ::InvalidateRect(window, nullptr, FALSE); }

    virtual bool OnKey(WPARAM) { return false; }     // true when it's dealt with
    virtual void OnPadKey(WORD, bool /*repeated*/) {}
    virtual void OnPaint(HDC dc, const RECT& area) = 0;
    virtual LRESULT OnMessage(UINT message, WPARAM wide, LPARAM narrow)
    {
        return ::DefWindowProcW(window, message, wide, narrow);
    }

    HWND window = nullptr;
    const HWND owner;
    const UINT dpi;
    const HFONT font;
    const HFONT boldFont;
    const HFONT smallFont;

private:
    HFONT MakeFont(int size, int weight) const
    {
        return ::CreateFontW(-Scale(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }

    RECT Surroundings() const
    {
        RECT area{};
        if (owner && !::IsIconic(owner) && ::GetClientRect(owner, &area) && area.right > 0 && area.bottom > 0)
        {
            ::MapWindowPoints(owner, nullptr, reinterpret_cast<POINT*>(&area), 2);
            return area;
        }
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
        return area;
    }

    void Paint()
    {
        PAINTSTRUCT paint{};
        const HDC dc = ::BeginPaint(window, &paint);
        RECT area{};
        ::GetClientRect(window, &area);
        const HDC memory = ::CreateCompatibleDC(dc);
        const HBITMAP bitmap = ::CreateCompatibleBitmap(dc, area.right, area.bottom);
        const HGDIOBJ oldBitmap = ::SelectObject(memory, bitmap);
        const HGDIOBJ oldFont = ::SelectObject(memory, font);
        ::SetBkMode(memory, TRANSPARENT);
        FillArea(memory, area, kBackColor);
        OnPaint(memory, area);
        ::BitBlt(dc, 0, 0, area.right, area.bottom, memory, 0, 0, SRCCOPY);
        ::SelectObject(memory, oldFont);
        ::SelectObject(memory, oldBitmap);
        ::DeleteObject(bitmap);
        ::DeleteDC(memory);
        ::EndPaint(window, &paint);
    }

    void ReadPads()
    {
        XINPUT_KEYSTROKE stroke{};
        while (window && pads::GetKeystroke(XUSER_INDEX_ANY, &stroke) == ERROR_SUCCESS)
        {
            if (stroke.Flags & XINPUT_KEYSTROKE_KEYDOWN)
                OnPadKey(stroke.VirtualKey, (stroke.Flags & XINPUT_KEYSTROKE_REPEAT) != 0);
        }
    }

    static LRESULT CALLBACK Procedure(HWND handle, UINT message, WPARAM wide, LPARAM narrow)
    {
        if (message == WM_NCCREATE)
        {
            auto* const created = static_cast<SystemWindow*>(reinterpret_cast<CREATESTRUCTW*>(narrow)->lpCreateParams);
            created->window = handle;
            ::SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        }
        auto* const self = reinterpret_cast<SystemWindow*>(::GetWindowLongPtrW(handle, GWLP_USERDATA));
        if (!self)
            return ::DefWindowProcW(handle, message, wide, narrow);
        switch (message)
        {
        case WM_PAINT:
            self->Paint();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            self->Close();
            return 0;
        case WM_TIMER:
            if (wide == kPadTimer)
            {
                self->ReadPads();
                return 0;
            }
            break;
        case WM_NCDESTROY:
            ::SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
            self->window = nullptr;
            ::PostThreadMessageW(::GetCurrentThreadId(), WM_NULL, 0, 0); // so that Run looks again
            return ::DefWindowProcW(handle, message, wide, narrow);
        default:
            break;
        }
        return self->OnMessage(message, wide, narrow);
    }
};

constexpr DWORD kDialogStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;

// A text box over a small keyboard, which the pad and the mouse can press.
class TextWindow : public SystemWindow
{
public:
    explicit TextWindow(TextEntry entry_) : entry(std::move(entry_)), description(Wide(entry.description))
    {
        width = Scale(620);
        const int side = Scale(20);
        const int gap = Scale(6);
        const int keyWidth = (width - 2 * side - (kColumns - 1) * gap) / kColumns;
        const int keyHeight = Scale(40);
        int y = side;
        if (!description.empty())
        {
            const int height = std::min(MeasureHeight(description, width - 2 * side), static_cast<LONG>(Scale(160)));
            descriptionArea = {side, y, width - side, y + height};
            y += height + Scale(12);
        }
        editArea = {side, y, width - side, y + Scale(34)};
        y = editArea.bottom + Scale(14);
        for (int i = 0; i < kRows; ++i)
        {
            for (int j = 0; j < kColumns; ++j)
            {
                const int x = side + j * (keyWidth + gap);
                keys[i][j] = {x, y, x + keyWidth, y + keyHeight};
            }
            y += keyHeight + gap;
        }
        for (int i = 0; i < kColumns; i += 2) // the last row's keys are two columns wide
            keys[kRows - 1][i].right = keys[kRows - 1][i + 1].right;
        hintArea = {side, y + gap, width - side, y + gap + Scale(24)};
        height_ = hintArea.bottom + Scale(12);
    }
    ~TextWindow() override { ::DeleteObject(editBrush); }

    bool Open()
    {
        if (!Create(Wide(entry.title), kDialogStyle, 0, width, height_, 0))
            return false;
        edit = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", Wide(entry.text.substr(0, entry.capacity)).c_str(),
                                 WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, editArea.left, editArea.top,
                                 editArea.right - editArea.left, editArea.bottom - editArea.top, window, nullptr,
                                 ::GetModuleHandleW(nullptr), nullptr);
        if (!edit)
            return false;
        ::SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        ::SendMessageW(edit, EM_SETLIMITTEXT, entry.capacity, 0);
        const int end = ::GetWindowTextLengthW(edit);
        ::SendMessageW(edit, EM_SETSEL, static_cast<WPARAM>(end), end);
        Activate();
        return true;
    }

    bool accepted = false;
    std::u16string text;

protected:
    bool OnKey(WPARAM key) override
    {
        if (key == VK_RETURN)
            Accept();
        else if (key == VK_ESCAPE)
            Close();
        else
            return false;
        return true;
    }

    void OnPadKey(WORD key, bool repeated) override
    {
        switch (key)
        {
        case VK_PAD_DPAD_UP:
        case VK_PAD_LTHUMB_UP:
            Move(-1, 0);
            return;
        case VK_PAD_DPAD_DOWN:
        case VK_PAD_LTHUMB_DOWN:
            Move(1, 0);
            return;
        case VK_PAD_DPAD_LEFT:
        case VK_PAD_LTHUMB_LEFT:
            Move(0, -1);
            return;
        case VK_PAD_DPAD_RIGHT:
        case VK_PAD_LTHUMB_RIGHT:
            Move(0, 1);
            return;
        case VK_PAD_X:
            Type(kBackspace);
            return;
        default:
            break;
        }
        if (repeated)
            return;
        if (key == VK_PAD_A)
            Press(row, column);
        else if (key == VK_PAD_Y)
            Type(L' ');
        else if (key == VK_PAD_LSHOULDER || key == VK_PAD_RSHOULDER)
            Shift();
        else if (key == VK_PAD_START)
            Accept();
        else if (key == VK_PAD_B || key == VK_PAD_BACK)
            Close();
    }

    void OnPaint(HDC dc, const RECT&) override
    {
        DrawLine(dc, font, kTextColor, description, descriptionArea, DT_WORDBREAK | DT_END_ELLIPSIS);
        for (int i = 0; i < kRows; ++i)
        {
            for (int j = 0; j < kColumns; j += Step(i))
            {
                const bool chosen = i == row && j == KeyColumn(i, column);
                FillArea(dc, keys[i][j], chosen ? kAccentColor : kPanelColor);
                DrawLine(dc, font, chosen ? kBackColor : kTextColor, Label(i, j), keys[i][j],
                         DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        DrawLine(dc, smallFont, kDimColor, L"A type    X delete    Y space    LB shift    Start OK    B cancel",
                 hintArea, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    LRESULT OnMessage(UINT message, WPARAM wide, LPARAM narrow) override
    {
        switch (message)
        {
        case WM_SETFOCUS:
            if (edit)
                ::SetFocus(edit);
            return 0;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        {
            const POINT point{GET_X_LPARAM(narrow), GET_Y_LPARAM(narrow)};
            for (int i = 0; i < kRows; ++i)
            {
                for (int j = 0; j < kColumns; j += Step(i))
                {
                    if (!::PtInRect(&keys[i][j], point))
                        continue;
                    row = i;
                    column = j;
                    Redraw();
                    Press(i, j);
                    return 0;
                }
            }
            return 0;
        }
        case WM_CTLCOLOREDIT:
        {
            const auto dc = reinterpret_cast<HDC>(wide);
            ::SetTextColor(dc, kTextColor);
            ::SetBkColor(dc, kPanelColor);
            return reinterpret_cast<LRESULT>(editBrush);
        }
        default:
            return SystemWindow::OnMessage(message, wide, narrow);
        }
    }

private:
    static constexpr int kColumns = 10;
    static constexpr int kRows = 6;
    static constexpr wchar_t kBackspace = L'\b';
    static constexpr const wchar_t* kCharacters[kRows - 1] = {L"1234567890", L"qwertyuiop", L"asdfghjkl'",
                                                              L"zxcvbnm,.?", L"!-_@#&()/:"};
    static constexpr const wchar_t* kActions[kColumns / 2] = {L"Shift", L"Space", L"Delete", L"Cancel", L"OK"};

    static int Step(int i) { return i == kRows - 1 ? 2 : 1; }
    static int KeyColumn(int i, int j) { return i == kRows - 1 ? j & ~1 : j; }

    LONG MeasureHeight(const std::wstring& measured, int across) const
    {
        const HDC dc = ::GetDC(nullptr);
        const HGDIOBJ old = ::SelectObject(dc, font);
        RECT area{0, 0, across, 0};
        ::DrawTextW(dc, measured.c_str(), static_cast<int>(measured.size()), &area,
                    DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        ::SelectObject(dc, old);
        ::ReleaseDC(nullptr, dc);
        return area.bottom;
    }

    wchar_t CharacterAt(int i, int j) const
    {
        const wchar_t character = kCharacters[i][j];
        return shifted && character >= L'a' && character <= L'z' ? static_cast<wchar_t>(character - L'a' + L'A')
                                                                 : character;
    }

    std::wstring Label(int i, int j) const
    {
        return i == kRows - 1 ? std::wstring(kActions[j / 2]) : std::wstring(1, CharacterAt(i, j));
    }

    void Move(int down, int right) // by one key, around the edges
    {
        row = (row + down + kRows) % kRows;
        column = (KeyColumn(row, column) + right * Step(row) + kColumns) % kColumns;
        Redraw();
    }

    void Shift()
    {
        shifted = !shifted;
        Redraw();
    }

    void Type(wchar_t character) { ::SendMessageW(edit, WM_CHAR, character, 1); }

    void Press(int i, int j)
    {
        if (i != kRows - 1)
        {
            Type(CharacterAt(i, j));
            return;
        }
        switch (j / 2)
        {
        case 0:
            Shift();
            break;
        case 1:
            Type(L' ');
            break;
        case 2:
            Type(kBackspace);
            break;
        case 3:
            Close();
            break;
        default:
            Accept();
            break;
        }
    }

    void Accept()
    {
        std::wstring typed(static_cast<size_t>(::GetWindowTextLengthW(edit)) + 1, L'\0');
        const int length = ::GetWindowTextW(edit, typed.data(), static_cast<int>(typed.size()));
        text.assign(typed.begin(), typed.begin() + length);
        accepted = true;
        Close();
    }

    const TextEntry entry;
    const std::wstring description;
    const HBRUSH editBrush = ::CreateSolidBrush(kPanelColor);
    HWND edit = nullptr;
    int width = 0;
    int height_ = 0;
    RECT descriptionArea{};
    RECT editArea{};
    RECT hintArea{};
    RECT keys[kRows][kColumns]{};
    int row = 1; // the pad's choice
    int column = 0;
    bool shifted = false;
};

// A list that scrolls, with each achievement's picture, texts and score.
class AchievementWindow : public SystemWindow
{
public:
    explicit AchievementWindow(std::vector<AchievementRow> rows_)
        : rows(std::move(rows_)), rowHeight(Scale(84)), pictureSize(Scale(56))
    {
        for (const AchievementRow& row : rows)
            pictures.push_back(ReadPicture(row.image, pictureSize, kPanelColor, row.earned ? 255 : 80));
    }

    bool Open(const std::u16string& title)
    {
        const RECT screen = WorkArea();
        const int height = std::min(Scale(600), static_cast<int>(screen.bottom - screen.top) * 4 / 5);
        if (!Create(Wide(title), kDialogStyle | WS_VSCROLL, 0, Scale(720), height, 0))
            return false;
        ScrollTo(0);
        Activate();
        return true;
    }

protected:
    bool OnKey(WPARAM key) override
    {
        switch (key)
        {
        case VK_UP:
            ScrollTo(offset - rowHeight);
            return true;
        case VK_DOWN:
            ScrollTo(offset + rowHeight);
            return true;
        case VK_PRIOR:
            ScrollTo(offset - PageHeight());
            return true;
        case VK_NEXT:
            ScrollTo(offset + PageHeight());
            return true;
        case VK_HOME:
            ScrollTo(0);
            return true;
        case VK_END:
            ScrollTo(ListHeight());
            return true;
        case VK_RETURN:
        case VK_ESCAPE:
            Close();
            return true;
        default:
            return false;
        }
    }

    void OnPadKey(WORD key, bool repeated) override
    {
        if (key == VK_PAD_DPAD_UP || key == VK_PAD_LTHUMB_UP)
            ScrollTo(offset - rowHeight);
        else if (key == VK_PAD_DPAD_DOWN || key == VK_PAD_LTHUMB_DOWN)
            ScrollTo(offset + rowHeight);
        else if (key == VK_PAD_LSHOULDER)
            ScrollTo(offset - PageHeight());
        else if (key == VK_PAD_RSHOULDER)
            ScrollTo(offset + PageHeight());
        else if (!repeated && (key == VK_PAD_A || key == VK_PAD_B || key == VK_PAD_START || key == VK_PAD_BACK))
            Close();
    }

    void OnPaint(HDC dc, const RECT& area) override
    {
        const int gap = Scale(4);
        const int inside = Scale(14);
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const int top = static_cast<int>(i) * rowHeight - offset;
            if (top + rowHeight <= 0 || top >= area.bottom)
                continue;
            const AchievementRow& row = rows[i];
            const RECT panel{gap, top + gap / 2, area.right - gap, top + rowHeight - gap / 2};
            FillArea(dc, panel, kPanelColor);
            DrawPicture(dc, panel.left + inside, top + (rowHeight - pictureSize) / 2, pictureSize, pictures[i]);
            const int left = panel.left + 2 * inside + pictureSize;
            const int right = panel.right - Scale(80);
            const int middle = top + Scale(34);
            const COLORREF color = row.earned ? kTextColor : kDimColor;
            DrawLine(dc, boldFont, color, Wide(row.name), {left, top + Scale(8), right, middle},
                     DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            DrawLine(dc, smallFont, kDimColor, Wide(row.description), {left, middle, right, panel.bottom - Scale(4)},
                     DT_WORDBREAK | DT_END_ELLIPSIS);
            DrawLine(dc, boldFont, row.earned ? kAccentColor : kDimColor, std::to_wstring(row.score) + L"G",
                     {right, top, panel.right - inside, top + rowHeight}, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        }
    }

    LRESULT OnMessage(UINT message, WPARAM wide, LPARAM narrow) override
    {
        switch (message)
        {
        case WM_MOUSEWHEEL:
            ScrollTo(offset - ::MulDiv(GET_WHEEL_DELTA_WPARAM(wide), rowHeight, WHEEL_DELTA));
            return 0;
        case WM_VSCROLL:
            OnScrollBar(LOWORD(wide));
            return 0;
        default:
            return SystemWindow::OnMessage(message, wide, narrow);
        }
    }

private:
    RECT WorkArea() const
    {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        ::GetMonitorInfoW(::MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &monitor);
        return monitor.rcWork;
    }

    int PageHeight() const
    {
        RECT area{};
        ::GetClientRect(window, &area);
        return area.bottom;
    }

    int ListHeight() const { return static_cast<int>(rows.size()) * rowHeight; }

    void ScrollTo(int to)
    {
        const int page = PageHeight();
        offset = std::clamp(to, 0, std::max(0, ListHeight() - page));
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_PAGE | SIF_POS | SIF_RANGE;
        info.nMax = ListHeight() - 1;
        info.nPage = static_cast<UINT>(page);
        info.nPos = offset;
        ::SetScrollInfo(window, SB_VERT, &info, TRUE);
        Redraw();
    }

    void OnScrollBar(int action)
    {
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_TRACKPOS;
        switch (action)
        {
        case SB_LINEUP:
            ScrollTo(offset - rowHeight);
            break;
        case SB_LINEDOWN:
            ScrollTo(offset + rowHeight);
            break;
        case SB_PAGEUP:
            ScrollTo(offset - PageHeight());
            break;
        case SB_PAGEDOWN:
            ScrollTo(offset + PageHeight());
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
            if (::GetScrollInfo(window, SB_VERT, &info))
                ScrollTo(info.nTrackPos);
            break;
        default:
            break;
        }
    }

    const std::vector<AchievementRow> rows;
    const int rowHeight;
    const int pictureSize;
    std::vector<std::vector<uint32_t>> pictures;
    int offset = 0;
};

struct Toast
{
    std::wstring title;
    std::wstring text;
    std::string image;
};

// Fades in and out over the game, and takes neither the focus nor clicks.
class ToastWindow : public SystemWindow
{
public:
    explicit ToastWindow(Toast toast_)
        : toast(std::move(toast_)), pictureSize(Scale(56)),
          picture(ReadPicture(toast.image, pictureSize, kBackColor, 255))
    {
    }

    bool Open(uint32_t position)
    {
        constexpr DWORD kExtended = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
        if (!Create(toast.title, WS_POPUP, kExtended, Scale(420), Scale(80), position))
            return false;
        ::SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA);
        ::ShowWindow(window, SW_SHOWNOACTIVATE);
        started = ::GetTickCount64();
        ::SetTimer(window, kFadeTimer, kPadTimerMs, nullptr);
        return true;
    }

protected:
    void OnPaint(HDC dc, const RECT& area) override
    {
        const int inside = Scale(12);
        FillArea(dc, {0, 0, Scale(5), area.bottom}, kAccentColor);
        DrawPicture(dc, inside + Scale(4), (area.bottom - pictureSize) / 2, pictureSize, picture);
        const int left = 2 * inside + pictureSize + Scale(4);
        const int middle = area.bottom / 2;
        DrawLine(dc, boldFont, kTextColor, toast.title, {left, inside, area.right - inside, middle},
                 DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        DrawLine(dc, font, kDimColor, toast.text, {left, middle, area.right - inside, area.bottom - inside},
                 DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }

    LRESULT OnMessage(UINT message, WPARAM wide, LPARAM narrow) override
    {
        if (message != WM_TIMER || wide != kFadeTimer)
            return SystemWindow::OnMessage(message, wide, narrow);
        const ULONGLONG shown = ::GetTickCount64() - started;
        if (shown >= kShownMs)
        {
            Close();
            return 0;
        }
        const ULONGLONG edge = std::min({shown, kShownMs - shown, kFadeMs});
        ::SetLayeredWindowAttributes(window, 0, static_cast<BYTE>(edge * kOpacity / kFadeMs), LWA_ALPHA);
        return 0;
    }

private:
    static constexpr UINT_PTR kFadeTimer = 2;
    static constexpr ULONGLONG kShownMs = 5000;
    static constexpr ULONGLONG kFadeMs = 300;
    static constexpr ULONGLONG kOpacity = 240;

    const Toast toast;
    const int pictureSize;
    const std::vector<uint32_t> picture;
    ULONGLONG started = 0;
};

struct ToastQueue
{
    std::mutex mutex;
    std::condition_variable added;
    std::deque<Toast> waiting;
    bool running = false;
};

ToastQueue& Toasts()
{
    static auto* const queue = new ToastQueue; // its thread runs until the process ends
    return *queue;
}

std::atomic<uint32_t> s_toastPosition{kBottom};

void RunToasts()
{
    ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const ComScope com;
    ToastQueue& queue = Toasts();
    for (;;)
    {
        Toast toast;
        {
            std::unique_lock lock(queue.mutex);
            queue.added.wait(lock, [&] { return !queue.waiting.empty(); });
            toast = std::move(queue.waiting.front());
            queue.waiting.pop_front();
        }
        ToastWindow window(std::move(toast));
        if (window.Open(s_toastPosition))
            window.Run();
    }
}
} // namespace

void ShowTextEntry(TextEntry entry, std::function<void(bool accepted, const std::u16string& text)> done)
{
    std::thread([entry = std::move(entry), done = std::move(done)] {
        ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        bool accepted = false;
        std::u16string text;
        {
            TextWindow window(entry);
            if (window.Open())
                window.Run();
            accepted = window.accepted;
            text = window.text;
        }
        done(accepted, text);
    }).detach();
}

void ShowAchievementList(std::u16string title, std::vector<AchievementRow> rows, std::function<void()> closed)
{
    std::thread([title = std::move(title), rows = std::move(rows), closed = std::move(closed)] {
        ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        {
            const ComScope com;
            AchievementWindow window(rows);
            if (window.Open(title))
                window.Run();
        }
        closed();
    }).detach();
}

void ShowToast(std::u16string title, std::u16string text, std::string image)
{
    ToastQueue& queue = Toasts();
    const std::lock_guard lock(queue.mutex);
    queue.waiting.push_back({Wide(title), Wide(text), std::move(image)});
    if (!queue.running)
    {
        queue.running = true;
        std::thread(RunToasts).detach();
    }
    queue.added.notify_one();
}

void SetToastPosition(uint32_t position)
{
    s_toastPosition = position;
}
} // namespace platform
