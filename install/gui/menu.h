#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "install/gui/canvas.h"
#include "install/install.h"
#include "install/monitor.h"

namespace install
{
// What the installer's window shows: choosing the game's files, the work on them, and whether to pack the result.
class Menu
{
public:
    // What the window has to ask the user for.
    enum class Question
    {
        None,
        Disc,
        TitleUpdate,
        Dlc,
        Folder,
        Quit, // nothing to ask, the window should close
    };

    struct Input
    {
        int step = 0; // to the row above (-1) or below (1)
        bool isActivated = false;
        bool isLeft = false; // Escape
        bool isMouseMoved = false;
        bool isClicked = false;
        Point mouse;
    };

    explicit Menu(std::filesystem::path folder);
    ~Menu();

    Question Update(const Input& input);
    void Answer(Question question, const std::vector<std::filesystem::path>& paths); // none when it was cancelled
    void Draw(Canvas& canvas, double seconds) const;
    void Quit(); // once the work that's running has stopped

private:
    enum class Page
    {
        Files,
        Work,
        Packing, // the choice
        Done,
    };

    struct Row
    {
        std::string label;
        std::string value;
        bool isPath = false;
        bool isNeeded = false;
        bool isEnabled = true;
        std::string about;
    };

    // One job on a thread of its own.
    struct Job
    {
        Monitor monitor;
        std::string why;
        bool isFinished = false;
        std::atomic<bool> isOver = false;
        std::thread thread;
    };

    std::vector<Row> Rows() const;
    Question Activate();
    void Look(); // at what's in the folder already
    bool IsReady() const;
    void Show(Page next);
    void Start(bool isPacking);
    void Finish();
    Box RowBox(size_t index) const;
    void DrawCorners(Canvas& canvas, double seconds) const;
    void DrawWork(Canvas& canvas) const;

    Options options; // the disc, title update and packages are those just chosen
    std::filesystem::path folder;
    bool hasDisc = false; // extracted
    bool hasTitleUpdate = false;
    uint32_t dlcCount = 0;
    bool isConverted = false;
    bool hasPacks = false;

    Page page = Page::Files;
    size_t selected = 0;
    std::string message;
    bool isMessageBad = false;
    bool isPackingChosen = false;
    bool isRepacking = false; // the choice was asked for, and doesn't come after an install
    bool isQuitting = false;
    std::unique_ptr<Job> job;
};
} // namespace install
