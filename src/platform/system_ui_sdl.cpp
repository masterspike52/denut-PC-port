#include "platform/system_ui.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#include "platform/letters.h"
#include "platform/main_thread_sdl.h"
#include "platform/pads.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "platform/window.h"
#include "render/d3dx_image.h"
#include "render/panels.h"

// The system UI as panels over the game's picture, so it's there in full screen and on systems with one window only.
namespace platform
{
namespace
{
using letters::Face;

constexpr uint32_t kBackColor = 0xFF1C1E24;
constexpr uint32_t kPanelColor = 0xFF2E313A;
constexpr uint32_t kAccentColor = 0xFFE69628;
constexpr uint32_t kTextColor = 0xFFF0F0F0;
constexpr uint32_t kDimColor = 0xFFA0A4AC;

constexpr uint32_t kTop = 1; // XNOTIFYUI_POS
constexpr uint32_t kBottom = 2;
constexpr uint32_t kLeft = 4;
constexpr uint32_t kRight = 8;

constexpr float kFont = 17.0f;
constexpr float kBoldFont = 18.0f;
constexpr float kSmallFont = 14.0f;
constexpr float kTitleHeight = 44.0f;
constexpr float kUnitsDown = 900.0f; // the window's height, which all sizes here are in proportion to
constexpr float kLeastScale = 0.75f; // or the texts can't be read
constexpr uint32_t kStepMs = 15;
constexpr int kStaleKeystrokes = 64;

struct Area // in units
{
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    bool Has(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
};

enum class Side
{
    Left,
    Middle,
    Right,
};

struct View // of the game's window
{
    uint32_t width = 0;
    uint32_t height = 0;
    float scale = 1.0f; // pixels per unit

    bool operator==(const View&) const = default;
};

View CurrentView()
{
    View view;
    GameWindowSize(&view.width, &view.height);
    view.scale = std::max(static_cast<float>(view.height) / kUnitsDown, kLeastScale);
    return view;
}

// The one colour over the other, by a share of up to 255.
uint32_t Mix(uint32_t under, uint32_t over, uint32_t share)
{
    uint32_t mixed = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8)
    {
        const uint32_t sum = (over >> shift & 0xFF) * share + (under >> shift & 0xFF) * (255 - share);
        mixed |= (sum + 127) / 255 << shift;
    }
    return mixed;
}

// An image's pixels, multiplied by their alpha, of which size x size ones can be made.
class Image
{
public:
    explicit Image(const std::string& path)
    {
        std::vector<uint8_t> file;
        render::ImageFileInfo info{};
        if (path.empty() || !ReadWholeFile(path, &file) ||
            !render::ReadImageFile(file.data(), static_cast<uint32_t>(file.size()), &info, &texels))
            return;
        width = info.width;
        height = info.height;
    }

    bool IsRead() const { return width && height; }

    // The mean of what a pixel covers, with its alpha in the last.
    void Sample(int x, int y, int size, float (&out)[4]) const
    {
        const float across = static_cast<float>(width) / static_cast<float>(size);
        const float down = static_cast<float>(height) / static_cast<float>(size);
        const float left = static_cast<float>(x) * across;
        const float top = static_cast<float>(y) * down;
        float whole = 0.0f;
        std::fill(std::begin(out), std::end(out), 0.0f);
        for (auto i = static_cast<uint32_t>(top); i < height && static_cast<float>(i) < top + down; ++i)
        {
            const float covered = Overlap(static_cast<float>(i), top, top + down);
            for (auto j = static_cast<uint32_t>(left); j < width && static_cast<float>(j) < left + across; ++j)
            {
                const float share = covered * Overlap(static_cast<float>(j), left, left + across);
                const uint8_t* const texel = &texels[(size_t{i} * width + j) * 4];
                const float alpha = static_cast<float>(texel[3]) / 255.0f;
                for (int k = 0; k < 3; ++k)
                    out[k] += share * alpha * static_cast<float>(texel[k]);
                out[3] += share * alpha;
                whole += share;
            }
        }
        for (float& value : out)
            value /= std::max(whole, 1e-6f);
    }

private:
    static float Overlap(float at, float from, float to) { return std::min(at + 1.0f, to) - std::max(at, from); }

    std::vector<uint8_t> texels;
    uint32_t width = 0;
    uint32_t height = 0;
};

// Draws a panel in units, onto pixels.
class Canvas
{
public:
    Canvas(const View& view_, float width, float height)
        : scale(view_.scale), across(Pixel(width)), down(Pixel(height)),
          pixels(static_cast<size_t>(across) * static_cast<size_t>(down), kBackColor)
    {
    }

    void Fill(const Area& area, uint32_t color)
    {
        for (int y = std::max(Pixel(area.top), 0); y < std::min(Pixel(area.bottom), down); ++y)
        {
            for (int x = std::max(Pixel(area.left), 0); x < std::min(Pixel(area.right), across); ++x)
                At(x, y) = color;
        }
    }

    // One line in the middle of the area's height, shortened to its width.
    void Line(std::string_view text, Face face, float size, uint32_t color, const Area& area, Side side = Side::Left)
    {
        const float width = (area.right - area.left) * scale;
        const letters::Cover cover = letters::Draw(letters::Shorten(text, face, size * scale, width), face, size * scale);
        const int room = Pixel(area.right) - Pixel(area.left) - cover.width;
        const int x = Pixel(area.left) + (side == Side::Left ? 0 : side == Side::Middle ? room / 2 : room);
        Blend(cover, x, (Pixel(area.top) + Pixel(area.bottom) - cover.height) / 2, color, area);
    }

    // As many lines as there's room for.
    void Paragraph(std::string_view text, float size, uint32_t color, const Area& area)
    {
        const std::vector<std::string> lines =
            letters::Break(text, Face::Regular, size * scale, (area.right - area.left) * scale);
        const float height = LineHeight(size);
        const size_t count = std::max<size_t>(static_cast<size_t>((area.bottom - area.top) / height + 0.05f), 1);
        for (size_t i = 0; i < std::min(count, lines.size()); ++i)
        {
            const bool isCut = i + 1 == count && lines.size() > count;
            const float top = area.top + static_cast<float>(i) * height;
            Line(isCut ? lines[i] + " ..." : lines[i], Face::Regular, size, color, {area.left, top, area.right, top + height});
        }
    }

    void Picture(const Image& image, float left, float top, float edge, float strength)
    {
        const int size = Pixel(edge);
        for (int i = 0; image.IsRead() && i < size; ++i)
        {
            for (int j = 0; j < size; ++j)
            {
                const int x = Pixel(left) + j;
                const int y = Pixel(top) + i;
                if (x < 0 || y < 0 || x >= across || y >= down)
                    continue;
                float color[4];
                image.Sample(j, i, size, color);
                uint32_t mixed = 0xFF000000;
                for (uint32_t k = 0; k < 3; ++k)
                {
                    const auto under = static_cast<float>(At(x, y) >> (8 * k) & 0xFF);
                    const float value = color[k] * strength + under * (1.0f - color[3] * strength);
                    mixed |= static_cast<uint32_t>(std::clamp(value + 0.5f, 0.0f, 255.0f)) << (8 * k);
                }
                At(x, y) = mixed;
            }
        }
    }

    float LineHeight(float size) const { return letters::LineHeight(Face::Regular, size * scale) / scale; }
    float Width(std::string_view text, float size) const
    {
        return letters::Width(text, Face::Regular, size * scale) / scale;
    }

    // In the window, by XNOTIFYUI_POS bits.
    std::shared_ptr<const render::Panel> Finish(const View& view, uint32_t position, uint32_t opacity)
    {
        auto panel = std::make_shared<render::Panel>();
        const auto windowWidth = static_cast<int>(view.width);
        const auto windowHeight = static_cast<int>(view.height);
        panel->left = position & kLeft    ? windowWidth / 20
                      : position & kRight ? windowWidth - windowWidth / 20 - across
                                          : (windowWidth - across) / 2;
        panel->top = position & kTop      ? windowHeight / 20
                     : position & kBottom ? windowHeight - windowHeight / 20 - down
                                          : (windowHeight - down) / 2;
        panel->width = static_cast<uint32_t>(across);
        panel->height = static_cast<uint32_t>(down);
        if (opacity < 255)
        {
            for (uint32_t& pixel : pixels)
                pixel = Mix(0, pixel, opacity);
        }
        panel->pixels = std::move(pixels);
        return panel;
    }

private:
    int Pixel(float units) const { return static_cast<int>(std::lround(units * scale)); }
    uint32_t& At(int x, int y) { return pixels[static_cast<size_t>(y) * static_cast<size_t>(across) + static_cast<size_t>(x)]; }

    void Blend(const letters::Cover& cover, int left, int top, uint32_t color, const Area& clip)
    {
        const int first = std::max({0, -left, Pixel(clip.left) - left});
        const int last = std::min({cover.width, across - left, Pixel(clip.right) - left});
        for (int y = std::max(0, -top); y < std::min(cover.height, down - top); ++y)
        {
            for (int x = first; x < last; ++x)
            {
                const uint8_t share = cover.values[static_cast<size_t>(y * cover.width + x)];
                if (share)
                    At(left + x, top + y) = Mix(At(left + x, top + y), color, share);
            }
        }
    }

    const float scale;
    const int across;
    const int down;
    std::vector<uint32_t> pixels;
};

// What the keyboard and the mouse did, for the dialog that's open.
struct Input
{
    SDL_Keycode key = 0; // these are all 0 but for one
    std::string text;
    float wheel = 0.0f;
    bool isPress = false;
    float x = 0.0f; // of a press, in the window's pixels
    float y = 0.0f;
};

struct Inputs
{
    std::mutex mutex;
    std::deque<Input> waiting;
    std::atomic<bool> isOpen{false};
};

Inputs& TheInputs()
{
    static auto* const inputs = new Inputs;
    return *inputs;
}

std::u16string Utf16(std::string_view text)
{
    std::u16string out;
    const char* place = text.data();
    size_t left = text.size();
    while (const uint32_t character = SDL_StepUTF8(&place, &left))
    {
        if (character < 0x10000)
        {
            out.push_back(static_cast<char16_t>(character));
            continue;
        }
        out.push_back(static_cast<char16_t>(0xD800 + ((character - 0x10000) >> 10)));
        out.push_back(static_cast<char16_t>(0xDC00 + (character & 0x3FF)));
    }
    return out;
}

// One that the player works with, run on a thread of its own. There's one at a time.
class Dialog
{
public:
    Dialog() = default;
    virtual ~Dialog() = default;
    Dialog(const Dialog&) = delete;
    Dialog& operator=(const Dialog&) = delete;

    void Run() // until it's closed
    {
        static std::mutex s_open;
        const std::lock_guard lock(s_open);
        Inputs& inputs = TheInputs();
        {
            const std::lock_guard lockInputs(inputs.mutex);
            inputs.waiting.clear();
        }
        Keystroke stale{};
        for (int i = 0; i < kStaleKeystrokes && pads::GetKeystroke(kAnyUser, &stale) == 0; ++i)
        {
        }
        inputs.isOpen = true;
        while (!isClosed)
        {
            if (const View now = CurrentView(); now != view)
            {
                view = now;
                isStale = true;
            }
            if (std::exchange(isStale, false) && view.width && view.height)
                Show();
            SleepThread(kStepMs);
            ReadPads();
            ReadInputs();
        }
        inputs.isOpen = false;
        render::SetPanel(render::PanelPlace::Dialog, nullptr);
    }

protected:
    void Close() { isClosed = true; }
    void Redraw() { isStale = true; }
    float WindowHeight() const { return static_cast<float>(view.height) / view.scale; } // in units

    virtual Area Size() const = 0; // from 0
    virtual void OnPaint(Canvas& canvas) = 0;
    virtual void OnKey(SDL_Keycode key) = 0;
    virtual void OnPadKey(uint16_t key, bool isRepeated) = 0;
    virtual void OnText(std::string_view) {}
    virtual void OnPress(float /*x*/, float /*y*/) {}
    virtual void OnWheel(float) {}

private:
    void Show()
    {
        const Area size = Size();
        Canvas canvas(view, size.right, size.bottom);
        OnPaint(canvas);
        const std::shared_ptr<const render::Panel> panel = canvas.Finish(view, 0, 255);
        left = static_cast<float>(panel->left);
        top = static_cast<float>(panel->top);
        render::SetPanel(render::PanelPlace::Dialog, panel);
    }

    void ReadPads()
    {
        Keystroke stroke{};
        while (!isClosed && pads::GetKeystroke(kAnyUser, &stroke) == 0)
        {
            if (stroke.flags & pads::kPressed)
                OnPadKey(stroke.virtualKey, (stroke.flags & pads::kRepeated) != 0);
        }
    }

    void ReadInputs()
    {
        std::deque<Input> read;
        {
            const std::lock_guard lock(TheInputs().mutex);
            read.swap(TheInputs().waiting);
        }
        for (const Input& input : read)
        {
            if (isClosed)
                return;
            if (input.key)
                OnKey(input.key);
            else if (input.isPress)
                OnPress((input.x - left) / view.scale, (input.y - top) / view.scale);
            else if (input.wheel != 0.0f)
                OnWheel(input.wheel);
            else
                OnText(input.text);
        }
    }

    View view;
    float left = 0.0f; // of the panel, in the window's pixels
    float top = 0.0f;
    bool isClosed = false;
    bool isStale = true;
};

void DrawTitle(Canvas& canvas, const std::u16string& title, float width)
{
    canvas.Fill({0.0f, 0.0f, width, 3.0f}, kAccentColor);
    canvas.Line(letters::Utf8(title), Face::Bold, kBoldFont, kTextColor, {20.0f, 3.0f, width - 20.0f, kTitleHeight});
}

// A text box over a small keyboard, which the pad and the mouse can press.
class TextDialog : public Dialog
{
public:
    explicit TextDialog(TextEntry entry_)
        : text(entry_.text.substr(0, entry_.capacity)), entry(std::move(entry_)),
          description(letters::Utf8(entry.description)), caret(text.size())
    {
        float y = kTitleHeight + 6.0f;
        if (!description.empty())
        {
            const float line = letters::LineHeight(Face::Regular, kFont);
            const auto lines = static_cast<float>(letters::Break(description, Face::Regular, kFont, kWidth - 2.0f * kSide).size());
            descriptionArea = {kSide, y, kWidth - kSide, y + std::min(std::ceil(line * lines) + 2.0f, 160.0f)};
            y = descriptionArea.bottom + 12.0f;
        }
        editArea = {kSide, y, kWidth - kSide, y + 34.0f};
        y = editArea.bottom + 14.0f;
        for (int i = 0; i < kRows; ++i)
        {
            for (int j = 0; j < kColumns; ++j)
            {
                const float x = kSide + static_cast<float>(j) * (kKeyWidth + kGap);
                keys[i][j] = {x, y, x + kKeyWidth, y + kKeyHeight};
            }
            y += kKeyHeight + kGap;
        }
        for (int i = 0; i < kColumns; i += 2) // the last row's keys are two columns wide
            keys[kRows - 1][i].right = keys[kRows - 1][i + 1].right;
        hintArea = {kSide, y + kGap, kWidth - kSide, y + kGap + 24.0f};
    }

    std::u16string text;
    bool isAccepted = false;

protected:
    Area Size() const override { return {0.0f, 0.0f, kWidth, hintArea.bottom + 12.0f}; }

    void OnKey(SDL_Keycode key) override
    {
        switch (key)
        {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            Accept();
            break;
        case SDLK_ESCAPE:
            Close();
            break;
        case SDLK_BACKSPACE:
            Erase();
            break;
        case SDLK_DELETE:
            if (caret < text.size())
            {
                ++caret;
                Erase();
            }
            break;
        case SDLK_LEFT:
            MoveCaret(caret ? caret - 1 : 0);
            break;
        case SDLK_RIGHT:
            MoveCaret(caret + 1);
            break;
        case SDLK_HOME:
            MoveCaret(0);
            break;
        case SDLK_END:
            MoveCaret(text.size());
            break;
        default:
            break;
        }
    }

    void OnText(std::string_view typed) override { Type(Utf16(typed)); }

    void OnPadKey(uint16_t key, bool isRepeated) override
    {
        switch (key)
        {
        case pads::kKeyUp:
        case pads::kKeyLeftStickUp:
            Move(-1, 0);
            return;
        case pads::kKeyDown:
        case pads::kKeyLeftStickDown:
            Move(1, 0);
            return;
        case pads::kKeyLeft:
        case pads::kKeyLeftStickLeft:
            Move(0, -1);
            return;
        case pads::kKeyRight:
        case pads::kKeyLeftStickRight:
            Move(0, 1);
            return;
        case pads::kKeyX:
            Erase();
            return;
        default:
            break;
        }
        if (isRepeated)
            return;
        if (key == pads::kKeyA)
            Press(row, column);
        else if (key == pads::kKeyY)
            Type(u" ");
        else if (key == pads::kKeyLeftShoulder || key == pads::kKeyRightShoulder)
            Shift();
        else if (key == pads::kKeyStart)
            Accept();
        else if (key == pads::kKeyB || key == pads::kKeyBack)
            Close();
    }

    void OnPress(float x, float y) override
    {
        for (int i = 0; i < kRows; ++i)
        {
            for (int j = 0; j < kColumns; j += Step(i))
            {
                if (!keys[i][j].Has(x, y))
                    continue;
                row = i;
                column = j;
                Redraw();
                Press(i, j);
                return;
            }
        }
    }

    void OnPaint(Canvas& canvas) override
    {
        DrawTitle(canvas, entry.title, kWidth);
        if (!description.empty())
            canvas.Paragraph(description, kFont, kTextColor, descriptionArea);
        DrawText(canvas);
        for (int i = 0; i < kRows; ++i)
        {
            for (int j = 0; j < kColumns; j += Step(i))
            {
                const bool isChosen = i == row && j == KeyColumn(i, column);
                canvas.Fill(keys[i][j], isChosen ? kAccentColor : kPanelColor);
                canvas.Line(Label(i, j), Face::Regular, kFont, isChosen ? kBackColor : kTextColor, keys[i][j], Side::Middle);
            }
        }
        canvas.Line("A type    X delete    Y space    LB shift    Start OK    B cancel", Face::Regular, kSmallFont,
                    kDimColor, hintArea, Side::Middle);
    }

private:
    static constexpr int kColumns = 10;
    static constexpr int kRows = 6;
    static constexpr float kWidth = 620.0f;
    static constexpr float kSide = 20.0f;
    static constexpr float kGap = 6.0f;
    static constexpr float kKeyWidth = (kWidth - 2.0f * kSide - (kColumns - 1) * kGap) / kColumns;
    static constexpr float kKeyHeight = 40.0f;
    static constexpr const char* kCharacters[kRows - 1] = {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.?",
                                                           "!-_@#&()/:"};
    static constexpr const char* kActions[kColumns / 2] = {"Shift", "Space", "Delete", "Cancel", "OK"};

    static int Step(int i) { return i == kRows - 1 ? 2 : 1; }
    static int KeyColumn(int i, int j) { return i == kRows - 1 ? j & ~1 : j; }

    // From the first letter on that leaves the caret in the box.
    void DrawText(Canvas& canvas)
    {
        constexpr float kInside = 8.0f;
        const float room = editArea.right - editArea.left - 2.0f * kInside;
        const auto widthOf = [&](size_t from, size_t to)
        { return canvas.Width(letters::Utf8(std::u16string_view(text).substr(from, to - from)), kFont); };
        size_t first = 0;
        while (first < caret && widthOf(first, caret) > room - 2.0f)
            ++first;
        size_t last = text.size();
        while (last > caret && widthOf(first, last) > room)
            --last;
        canvas.Fill(editArea, kPanelColor);
        const float left = editArea.left + kInside;
        canvas.Line(letters::Utf8(std::u16string_view(text).substr(first, last - first)), Face::Regular, kFont, kTextColor,
                    {left, editArea.top, editArea.right, editArea.bottom});
        const float x = left + widthOf(first, caret);
        canvas.Fill({x, editArea.top + 6.0f, x + 1.5f, editArea.bottom - 6.0f}, kAccentColor);
    }

    char CharacterAt(int i, int j) const
    {
        const char character = kCharacters[i][j];
        return isShifted && character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
    }

    std::string Label(int i, int j) const
    {
        return i == kRows - 1 ? std::string(kActions[j / 2]) : std::string(1, CharacterAt(i, j));
    }

    void Move(int down, int right) // by one key, around the edges
    {
        row = (row + down + kRows) % kRows;
        column = (KeyColumn(row, column) + right * Step(row) + kColumns) % kColumns;
        Redraw();
    }

    void MoveCaret(size_t to)
    {
        caret = std::min(to, text.size());
        Redraw();
    }

    void Shift()
    {
        isShifted = !isShifted;
        Redraw();
    }

    void Type(std::u16string_view typed)
    {
        if (text.size() + typed.size() > entry.capacity)
            return;
        text.insert(caret, typed);
        MoveCaret(caret + typed.size());
    }

    void Erase()
    {
        if (!caret)
            return;
        text.erase(caret - 1, 1);
        MoveCaret(caret - 1);
    }

    void Press(int i, int j)
    {
        if (i != kRows - 1)
        {
            const auto character = static_cast<char16_t>(CharacterAt(i, j));
            Type({&character, 1});
            return;
        }
        switch (j / 2)
        {
        case 0:
            Shift();
            break;
        case 1:
            Type(u" ");
            break;
        case 2:
            Erase();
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
        isAccepted = true;
        Close();
    }

    const TextEntry entry;
    const std::string description;
    size_t caret;
    Area descriptionArea;
    Area editArea;
    Area hintArea;
    Area keys[kRows][kColumns];
    int row = 1; // the pad's choice
    int column = 0;
    bool isShifted = false;
};

// A list that scrolls, with each achievement's picture, texts and score.
class AchievementDialog : public Dialog
{
public:
    AchievementDialog(std::u16string title_, std::vector<AchievementRow> rows_)
        : title(std::move(title_)), rows(std::move(rows_))
    {
        for (const AchievementRow& row : rows)
            pictures.emplace_back(row.image);
    }

protected:
    Area Size() const override { return {0.0f, 0.0f, kWidth, kTitleHeight + PageHeight()}; }

    void OnKey(SDL_Keycode key) override
    {
        switch (key)
        {
        case SDLK_UP:
            ScrollTo(offset - kRowHeight);
            break;
        case SDLK_DOWN:
            ScrollTo(offset + kRowHeight);
            break;
        case SDLK_PAGEUP:
            ScrollTo(offset - PageHeight());
            break;
        case SDLK_PAGEDOWN:
            ScrollTo(offset + PageHeight());
            break;
        case SDLK_HOME:
            ScrollTo(0.0f);
            break;
        case SDLK_END:
            ScrollTo(ListHeight());
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_ESCAPE:
            Close();
            break;
        default:
            break;
        }
    }

    void OnPadKey(uint16_t key, bool isRepeated) override
    {
        if (key == pads::kKeyUp || key == pads::kKeyLeftStickUp)
            ScrollTo(offset - kRowHeight);
        else if (key == pads::kKeyDown || key == pads::kKeyLeftStickDown)
            ScrollTo(offset + kRowHeight);
        else if (key == pads::kKeyLeftShoulder)
            ScrollTo(offset - PageHeight());
        else if (key == pads::kKeyRightShoulder)
            ScrollTo(offset + PageHeight());
        else if (!isRepeated &&
                 (key == pads::kKeyA || key == pads::kKeyB || key == pads::kKeyStart || key == pads::kKeyBack))
            Close();
    }

    void OnWheel(float turns) override { ScrollTo(offset - turns * kRowHeight); }

    void OnPaint(Canvas& canvas) override
    {
        constexpr float kGap = 4.0f;
        constexpr float kInside = 14.0f;
        constexpr float kPicture = 56.0f;
        constexpr float kBar = 4.0f;
        ScrollTo(offset); // the window may have changed
        const float page = PageHeight();
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const float top = kTitleHeight + static_cast<float>(i) * kRowHeight - offset;
            if (top + kRowHeight <= kTitleHeight || top >= kTitleHeight + page)
                continue;
            const AchievementRow& row = rows[i];
            const Area panel{kGap, top + kGap / 2.0f, kWidth - 2.0f * kGap - kBar, top + kRowHeight - kGap / 2.0f};
            canvas.Fill(panel, kPanelColor);
            canvas.Picture(pictures[i], panel.left + kInside, top + (kRowHeight - kPicture) / 2.0f, kPicture,
                           row.earned ? 1.0f : 0.31f);
            const float left = panel.left + 2.0f * kInside + kPicture;
            const float right = panel.right - 80.0f;
            const float middle = top + 34.0f;
            canvas.Line(letters::Utf8(row.name), Face::Bold, kBoldFont, row.earned ? kTextColor : kDimColor,
                        {left, top + 8.0f, right, middle});
            canvas.Paragraph(letters::Utf8(row.description), kSmallFont, kDimColor, {left, middle, right, panel.bottom - 4.0f});
            canvas.Line(std::to_string(row.score) + "G", Face::Bold, kBoldFont, row.earned ? kAccentColor : kDimColor,
                        {right, top, panel.right - kInside, top + kRowHeight}, Side::Right);
        }
        if (ListHeight() > page)
        {
            const float top = kTitleHeight + page * offset / ListHeight();
            canvas.Fill({kWidth - kGap - kBar, top, kWidth - kGap, top + page * page / ListHeight()}, kDimColor);
        }
        canvas.Fill({0.0f, 0.0f, kWidth, kTitleHeight}, kBackColor); // over the row that's partly under it
        DrawTitle(canvas, title, kWidth);
    }

private:
    static constexpr float kWidth = 720.0f;
    static constexpr float kRowHeight = 84.0f;

    float PageHeight() const { return std::min(600.0f, WindowHeight() * 0.8f); }
    float ListHeight() const { return static_cast<float>(rows.size()) * kRowHeight; }

    void ScrollTo(float to)
    {
        const float wanted = std::clamp(to, 0.0f, std::max(0.0f, ListHeight() - PageHeight()));
        if (std::exchange(offset, wanted) != wanted)
            Redraw();
    }

    const std::u16string title;
    const std::vector<AchievementRow> rows;
    std::vector<Image> pictures;
    float offset = 0.0f;
};

struct Toast
{
    std::string title;
    std::string text;
    std::string image;
};

struct ToastQueue
{
    std::mutex mutex;
    std::condition_variable added;
    std::deque<Toast> waiting;
    bool isRunning = false;
};

ToastQueue& Toasts()
{
    static auto* const queue = new ToastQueue; // its thread runs until the process ends
    return *queue;
}

std::atomic<uint32_t> s_toastPosition{kBottom};

std::shared_ptr<const render::Panel> DrawToast(const Toast& toast, const Image& image, const View& view, uint32_t opacity)
{
    constexpr float kWidth = 420.0f;
    constexpr float kHeight = 80.0f;
    constexpr float kInside = 12.0f;
    constexpr float kPicture = 56.0f;
    constexpr float kEdge = 5.0f;
    constexpr float kTextLeft = 2.0f * kInside + kPicture + 4.0f;
    Canvas canvas(view, kWidth, kHeight);
    canvas.Fill({0.0f, 0.0f, kEdge, kHeight}, kAccentColor);
    canvas.Picture(image, kInside + 4.0f, (kHeight - kPicture) / 2.0f, kPicture, 1.0f);
    canvas.Line(toast.title, Face::Bold, kBoldFont, kTextColor, {kTextLeft, kInside, kWidth - kInside, kHeight / 2.0f});
    canvas.Line(toast.text, Face::Regular, kFont, kDimColor,
                {kTextLeft, kHeight / 2.0f, kWidth - kInside, kHeight - kInside});
    return canvas.Finish(view, s_toastPosition, opacity);
}

// Fades in and out over the game.
void RunToasts()
{
    constexpr uint32_t kShownMs = 5000;
    constexpr uint32_t kFadeMs = 300;
    constexpr uint32_t kOpacity = 240;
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
        const Image image(toast.image);
        const uint32_t started = TickCount();
        View view;
        uint32_t opacity = 0;
        for (uint32_t shown = 0; shown < kShownMs; shown = TickCount() - started)
        {
            const View now = CurrentView();
            const uint32_t wanted = std::min({shown, kShownMs - shown, kFadeMs}) * kOpacity / kFadeMs;
            if (now.width && now.height && (now != view || wanted != opacity))
                render::SetPanel(render::PanelPlace::Toast, DrawToast(toast, image, now, wanted));
            view = now;
            opacity = wanted;
            SleepThread(kStepMs);
        }
        render::SetPanel(render::PanelPlace::Toast, nullptr);
    }
}
} // namespace

namespace system_ui
{
bool TakeEvent(const SDL_Event& event)
{
    Inputs& inputs = TheInputs();
    if (!inputs.isOpen)
        return false;
    Input input;
    switch (event.type)
    {
    case SDL_EVENT_KEY_DOWN:
        if (event.key.key == SDLK_F11 || event.key.key == SDLK_F3 ||
            (event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT)))
            return false;
        input.key = event.key.key;
        break;
    case SDL_EVENT_TEXT_INPUT:
        input.text = event.text.text;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    {
        const float density = SDL_GetWindowPixelDensity(static_cast<SDL_Window*>(GameWindow()));
        input.isPress = event.button.button == SDL_BUTTON_LEFT;
        input.x = event.button.x * density;
        input.y = event.button.y * density;
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        input.wheel = event.wheel.y;
        break;
    default:
        return false;
    }
    const std::lock_guard lock(inputs.mutex);
    inputs.waiting.push_back(std::move(input));
    return true;
}
} // namespace system_ui

void ShowTextEntry(TextEntry entry, std::function<void(bool accepted, const std::u16string& text)> done)
{
    std::thread(
        [entry = std::move(entry), done = std::move(done)]
        {
            TextDialog dialog(entry);
            sdl::OnMainThread([] { SDL_StartTextInput(static_cast<SDL_Window*>(GameWindow())); });
            dialog.Run();
            sdl::OnMainThread([] { SDL_StopTextInput(static_cast<SDL_Window*>(GameWindow())); });
            done(dialog.isAccepted, dialog.isAccepted ? dialog.text : std::u16string());
        })
        .detach();
}

void ShowAchievementList(std::u16string title, std::vector<AchievementRow> rows, std::function<void()> closed)
{
    std::thread(
        [title = std::move(title), rows = std::move(rows), closed = std::move(closed)]
        {
            AchievementDialog(title, rows).Run();
            closed();
        })
        .detach();
}

void ShowToast(std::u16string title, std::u16string text, std::string image)
{
    ToastQueue& queue = Toasts();
    const std::lock_guard lock(queue.mutex);
    queue.waiting.push_back({letters::Utf8(title), letters::Utf8(text), std::move(image)});
    if (!queue.isRunning)
    {
        queue.isRunning = true;
        std::thread(RunToasts).detach();
    }
    queue.added.notify_one();
}

void SetToastPosition(uint32_t position)
{
    s_toastPosition = position;
}
} // namespace platform
