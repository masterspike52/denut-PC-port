#include "install/gui/menu.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <iterator>
#include <utility>

#include "install/extract.h"

namespace install
{
namespace
{
namespace fs = std::filesystem;

// The column in the middle that the rows are in.
constexpr float kColumnLeft = 560.0f;
constexpr float kColumnRight = 1500.0f;
constexpr float kRowHeight = 46.0f;
constexpr float kRowsTop = 400.0f;
constexpr float kLabelIndent = 34.0f;
constexpr float kValueIndent = 14.0f;
constexpr float kGap = 26.0f; // between a label and its value, and around the rows
constexpr float kTextSize = 27.0f;
constexpr float kSmallTextSize = 21.0f;
constexpr float kArrowSize = 8.0f;
constexpr float kRound = 7.0f;

constexpr float kBarHeight = 18.0f;
constexpr float kBarLine = 2.0f;
constexpr float kLineHeight = 30.0f; // of small text
constexpr float kHeadingHeight = 100.0f;
constexpr float kAboutHeight = 110.0f; // of the selected row's explanation, with a message under it

constexpr Colour kWhite = {1.0f, 1.0f, 1.0f, 1.0f};
constexpr Colour kDim = {1.0f, 1.0f, 1.0f, 0.43f};
constexpr Colour kNeeded = {1.0f, 0.87f, 0.47f, 1.0f};
constexpr Colour kBad = {1.0f, 0.65f, 0.6f, 1.0f};
constexpr Colour kHighlight = {1.0f, 1.0f, 1.0f, 0.15f};

// Each keeps its place from a corner of the window. The two at the bottom left mesh, 12 teeth with 8.
struct Gear
{
    Picture picture;
    Point middle;
    bool isRight, isBottom;
    double start, speed; // degrees, and degrees a second
};
constexpr double kCornerGearSpeed = 6.0;
constexpr Gear kGears[] = {
    {Picture::CornerGear, {41.4f, 1036.4f}, false, true, 12.8, kCornerGearSpeed},
    {Picture::MiddleGear, {377.2f, 784.2f}, false, true, 29.34, -kCornerGearSpeed * 12.0 / 8.0},
    {Picture::TopGear, {1723.4f, 197.1f}, true, false, 0.0, 4.0},
};
constexpr Point kLogoMiddle = {284.5f, 122.0f};

enum FileRow : size_t
{
    kDiscRow,
    kTitleUpdateRow,
    kDlcRow,
    kFolderRow,
    kInstallRow,
    kRepackRow,
    kQuitRow,
};

enum PackingRow : size_t
{
    kPackRow,
    kPackAndKeepRow,
    kLeaveRow,
    kBackRow, // only when repacking
};

constexpr const char* kStepLabels[] = {
    "EXTRACT THE GAME DISC", "EXTRACT TITLE UPDATE 3", "ADD THE DLC", "UNPACK THE ASSETS", "PACK THE ASSETS",
};
static_assert(std::size(kStepLabels) == static_cast<size_t>(Step::Count));

std::string Utf8(const fs::path& path)
{
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::string Sentence(std::string text)
{
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z')
        text[0] = static_cast<char>(text[0] - 'a' + 'A');
    if (!text.empty() && text.back() != '.')
        text += '.';
    return text;
}

// Shortened from its start, as a path's end says the most.
std::string Fit(Canvas& canvas, const std::string& text, float size, float room)
{
    if (canvas.TextWidth(text, size) <= room)
        return text;
    size_t start = 0;
    std::string shorter;
    do
    {
        ++start;
        while (start < text.size() && (text[start] & 0xC0) == 0x80) // not in the middle of a character
            ++start;
        shorter = "..." + text.substr(std::min(start, text.size()));
    } while (start < text.size() && canvas.TextWidth(shorter, size) > room);
    return shorter;
}

int Percent(const Monitor& monitor)
{
    const uint64_t total = monitor.Total();
    return total ? static_cast<int>(std::min(monitor.Done(), total) * 100 / total) : 0;
}
} // namespace

Menu::Menu(fs::path folder_) : folder(std::move(folder_))
{
    options.jobs = DefaultJobs();
    Look();
    Show(Page::Files);
}

Menu::~Menu()
{
    if (!job)
        return;
    job->monitor.Stop();
    job->thread.join();
}

void Menu::Look()
{
    options.game = folder / "assets";
    options.update = folder / "update";
    options.dlc = folder / "dlc";
    options.out = folder / "content";
    hasDisc = HasDisc(options.game);
    hasTitleUpdate = HasTitleUpdate(options.update);
    isConverted = IsConverted(options.out);
    hasPacks = HasPacks(options.out);
    dlcCount = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(options.dlc, error))
    {
        LivePackage package;
        std::string why;
        dlcCount += entry.is_regular_file(error) && OpenDlc(entry.path(), &package, &why) ? 1 : 0;
    }
}

bool Menu::IsReady() const
{
    return (hasDisc || !options.disc.empty()) && (hasTitleUpdate || !options.titleUpdate.empty());
}

void Menu::Show(Page next)
{
    page = next;
    selected = 0;
    if (page != Page::Files)
        return;
    if (!hasDisc && options.disc.empty())
        selected = kDiscRow;
    else
        selected = IsReady() ? kInstallRow : kTitleUpdateRow;
}

std::vector<Menu::Row> Menu::Rows() const
{
    const auto file = [](std::string label, const fs::path& chosen, bool isThere, const char* needed) {
        Row row{std::move(label)};
        row.isPath = !chosen.empty();
        row.isNeeded = !isThere && chosen.empty();
        row.value = row.isPath ? Utf8(chosen.filename()) : isThere ? "EXTRACTED" : needed;
        return row;
    };

    std::vector<Row> rows;
    switch (page)
    {
    case Page::Files:
    {
        rows.push_back(file("GAME DISC", options.disc, hasDisc, "CHOOSE THE .ISO FILE"));
        rows.back().about = "The image of your copy of the game's disc. Extracting it takes about 6 GB in the install "
                            "folder.";
        rows.push_back(file("TITLE UPDATE 3", options.titleUpdate, hasTitleUpdate, "CHOOSE THE TU_ FILE"));
        rows.back().about = "The package of the game's third title update as it comes off the Xbox. Its name starts "
                            "with TU_.";

        Row dlc{"DLC"};
        if (options.packages.size() == 1)
        {
            dlc.value = Utf8(options.packages[0].filename());
            dlc.isPath = true;
        }
        else if (!options.packages.empty())
        {
            dlc.value = std::format("{} PACKAGES", options.packages.size());
        }
        else
        {
            dlc.value = dlcCount ? "ADDED" : "NONE (OPTIONAL)";
        }
        dlc.about = "The game's downloaded content as it comes off the Xbox: a file with a long name of letters and "
                    "numbers. The game works without it.";
        rows.push_back(std::move(dlc));

        Row place{"INSTALL FOLDER", Utf8(folder), true};
        place.about = "The folder denut is in. What the game loads ends up in its content folder, which takes up "
                      "to 6 GB more.";
        rows.push_back(std::move(place));

        Row install{"INSTALL"};
        install.isEnabled = IsReady();
        install.about = install.isEnabled ? "Extracts the files you chose, then unpacks the game's assets. Assets that "
                                            "are unpacked already are only checked."
                                          : "Choose the game disc and title update 3 first.";
        rows.push_back(std::move(install));

        Row repack{"REPACK"};
        repack.isEnabled = isConverted;
        if (isConverted)
            repack.value = hasPacks ? "PACKED" : "NOT PACKED";
        repack.about = isConverted ? "Packs the assets that are installed already, without installing them again. You can "
                                     "also go back to the unpacked files."
                                   : "There's nothing to pack yet. INSTALL has to finish first.";
        rows.push_back(std::move(repack));
        rows.push_back({"QUIT"});
        break;
    }
    case Page::Work:
    {
        const bool isStopping = job && job->monitor.IsStopping();
        Row stop{isStopping ? "STOPPING..." : "STOP"};
        stop.isEnabled = !isStopping;
        rows.push_back(std::move(stop));
        break;
    }
    case Page::Packing:
    {
        rows.resize(kLeaveRow);
        rows[kPackRow] = {"PACK THEM, LOAD WHEN NEEDED", "RECOMMENDED"};
        rows[kPackRow].about = "Puts what the game loads into a pack for each world, about 1.1 GB in all. A pack is loaded "
                               "into memory once it's needed. Worlds load a lot faster that way, most of all from a hard "
                               "drive.";
        rows[kPackAndKeepRow] = {"PACK THEM, KEEP ALL IN MEMORY", "FASTEST"};
        rows[kPackAndKeepRow].about = "The same packs, but the game loads all of them into memory as it starts, so no world "
                                      "has to be read from the drive later. For PCs with 8 GB of memory or more.";
        Row leave{isRepacking ? "REMOVE THE PACKS" : "LEAVE THEM UNPACKED"};
        leave.isEnabled = !isRepacking || hasPacks;
        leave.about = leave.isEnabled ? "The game loads the separate files. That takes less room, but loading takes longer, "
                                        "most of all from a hard drive. If there are packs from before, they're removed."
                                      : "There are no packs. The game loads the separate files.";
        rows.push_back(std::move(leave));
        if (isRepacking)
            rows.push_back({"BACK"});
        break;
    }
    case Page::Done:
        rows.push_back({"QUIT"});
        rows.push_back({"BACK"});
        break;
    }
    return rows;
}

Box Menu::RowBox(size_t index) const
{
    float top = kRowsTop;
    if (page == Page::Work)
        top += static_cast<float>(std::size(kStepLabels)) * kRowHeight + kGap * 2.0f + kBarHeight + kLineHeight * 2.0f;
    else if (page == Page::Packing || page == Page::Done)
        top += kHeadingHeight;
    top += static_cast<float>(index) * kRowHeight;
    return {kColumnLeft, top, kColumnRight, top + kRowHeight};
}

Menu::Question Menu::Update(const Input& input)
{
    if (job && job->isOver)
        Finish();
    if (isQuitting)
        return job ? Question::None : Question::Quit;

    const size_t count = Rows().size();
    if (input.step)
        selected = (selected + (input.step > 0 ? 1 : count - 1)) % count;
    bool isActivated = input.isActivated;
    for (size_t i = 0; i < count; ++i)
    {
        if (!RowBox(i).Has(input.mouse) || (!input.isMouseMoved && !input.isClicked))
            continue;
        selected = i;
        isActivated |= input.isClicked;
    }
    if (input.isLeft)
    {
        if (page == Page::Work && job)
            job->monitor.Stop();
        else if (page != Page::Files)
            Show(Page::Files);
        return Question::None;
    }
    return isActivated && Rows()[selected].isEnabled ? Activate() : Question::None;
}

Menu::Question Menu::Activate()
{
    message.clear();
    switch (page)
    {
    case Page::Files:
        switch (selected)
        {
        case kDiscRow: return Question::Disc;
        case kTitleUpdateRow: return Question::TitleUpdate;
        case kDlcRow: return Question::Dlc;
        case kFolderRow: return Question::Folder;
        case kInstallRow:
            isRepacking = false;
            Start(false);
            break;
        case kRepackRow:
            isRepacking = true;
            Show(Page::Packing);
            break;
        default: return Question::Quit;
        }
        break;
    case Page::Work:
        if (job)
            job->monitor.Stop();
        break;
    case Page::Packing:
        if (selected == kBackRow)
        {
            Show(Page::Files);
            break;
        }
        options.packsAnew = isRepacking;
        options.pack = selected != kLeaveRow;
        options.keepsAll = selected == kPackAndKeepRow;
        Start(true);
        break;
    case Page::Done:
        if (!selected)
            return Question::Quit;
        Show(Page::Files);
        break;
    }
    return Question::None;
}

void Menu::Answer(Question question, const std::vector<fs::path>& paths)
{
    if (paths.empty())
        return;
    std::string why;
    DiscImage disc;
    LivePackage package;
    switch (question)
    {
    case Question::Disc:
        if (OpenGameDisc(paths[0], &disc, &why))
            options.disc = paths[0];
        break;
    case Question::TitleUpdate:
        if (OpenTitleUpdate(paths[0], &package, &why))
            options.titleUpdate = paths[0];
        break;
    case Question::Dlc:
        if (std::all_of(paths.begin(), paths.end(), [&](const fs::path& path) {
                LivePackage one;
                return OpenDlc(path, &one, &why);
            }))
            options.packages = paths;
        break;
    case Question::Folder:
        folder = paths[0];
        Look();
        break;
    default:
        return;
    }
    message = Sentence(why);
    isMessageBad = !why.empty();
    if (why.empty())
        Show(Page::Files);
}

void Menu::Start(bool isPacking)
{
    isPackingChosen = isPacking;
    job = std::make_unique<Job>();
    job->thread = std::thread([work = job.get(), chosen = options, isPacking] {
        try
        {
            work->isFinished = isPacking ? Pack(chosen, work->monitor, &work->why)
                                         : Extract(chosen, work->monitor, &work->why) &&
                                               Convert(chosen, work->monitor, &work->why);
        }
        catch (const std::exception& problem)
        {
            work->why = problem.what();
        }
        work->isOver = true;
    });
    Show(Page::Work);
}

void Menu::Finish()
{
    job->thread.join();
    const std::unique_ptr<Job> last = std::move(job);
    Look();
    message.clear();
    isMessageBad = false;
    if (!last->isFinished)
    {
        Show(isPackingChosen ? Page::Packing : Page::Files);
        isMessageBad = !last->why.empty();
        message = isMessageBad                  ? Sentence(last->why)
                  : !isPackingChosen            ? "Stopped. INSTALL carries on from where it was."
                  : hasPacks                    ? "Stopped. The packs from before are still there."
                                                : "Stopped. The assets are unpacked, but not packed.";
        return;
    }
    std::string first;
    if (const uint32_t problems = last->monitor.Problems(&first))
    {
        isMessageBad = true;
        message = std::format("{} assets couldn't be unpacked. INSTALL tries those again. The first was {}", problems,
                              Sentence(first));
    }
    if (!isPackingChosen)
    {
        options.disc.clear();
        options.titleUpdate.clear();
        options.packages.clear();
    }
    Show(isPackingChosen ? Page::Done : Page::Packing);
}

void Menu::Quit()
{
    isQuitting = true;
    if (job)
        job->monitor.Stop();
}

void Menu::DrawCorners(Canvas& canvas, double seconds) const
{
    const Box visible = canvas.Visible();
    canvas.Draw(Picture::Logo, {visible.left + kLogoMiddle.x, visible.top + kLogoMiddle.y}, 0.0f, false, false);
    for (const Gear& gear : kGears)
    {
        const Point middle = {gear.isRight ? visible.right - (kFrameWidth - gear.middle.x) : visible.left + gear.middle.x,
                              gear.isBottom ? visible.bottom - (kFrameHeight - gear.middle.y)
                                            : visible.top + gear.middle.y};
        canvas.Draw(gear.picture, middle, static_cast<float>(std::fmod(gear.start + seconds * gear.speed, 360.0)), false,
                    false);
    }
}

void Menu::DrawWork(Canvas& canvas) const
{
    const Monitor& monitor = job->monitor;
    const auto current = static_cast<size_t>(monitor.Current());
    const int percent = Percent(monitor);
    for (size_t i = 0; i < std::size(kStepLabels); ++i)
    {
        const float top = kRowsTop + static_cast<float>(i) * kRowHeight;
        const Box box = {kColumnLeft + kLabelIndent, top, kColumnRight - kValueIndent, top + kRowHeight};
        std::string value;
        if (i == static_cast<size_t>(Step::Pack) && !isPackingChosen)
            value = "YOUR CHOICE AFTERWARDS";
        else if (i == current)
            value = std::format("{}%", percent);
        else if (i < current)
            value = "DONE";
        if (i == static_cast<size_t>(Step::Dlc) && i < current && options.packages.empty() && !dlcCount)
            value = "NONE";
        const Colour& colour = i == current ? kWhite : kDim;
        canvas.Text(kStepLabels[i], kTextSize, box, TextPlace::Left, colour);
        canvas.Text(value, kTextSize, box, TextPlace::Right, colour);
    }

    const float barTop = kRowsTop + static_cast<float>(std::size(kStepLabels)) * kRowHeight + kGap;
    const Box bar = {kColumnLeft + kLabelIndent, barTop, kColumnRight - kValueIndent, barTop + kBarHeight};
    Box filled = bar;
    filled.right = bar.left + (bar.right - bar.left) * static_cast<float>(percent) / 100.0f;
    if (percent)
        canvas.Fill(filled, kRound / 2.0f, kWhite);
    canvas.Outline(bar, kRound / 2.0f, kBarLine, kWhite);
    const Box under = {bar.left, bar.bottom + 4.0f, bar.right, bar.bottom + 4.0f + kLineHeight};
    canvas.Text(Fit(canvas, monitor.File(), kSmallTextSize, under.right - under.left), kSmallTextSize, under,
                TextPlace::Left, kDim);
}

void Menu::Draw(Canvas& canvas, double seconds) const
{
    // The background's copies around the frame are mirrored, so a window of another shape has no seams.
    const Box visible = canvas.Visible();
    for (float row = std::floor(visible.top / kFrameHeight); row * kFrameHeight < visible.bottom; ++row)
    {
        for (float column = std::floor(visible.left / kFrameWidth); column * kFrameWidth < visible.right; ++column)
            canvas.Draw(Picture::Background, {(column + 0.5f) * kFrameWidth, (row + 0.5f) * kFrameHeight}, 0.0f,
                        std::fmod(column, 2.0f) != 0.0f, std::fmod(row, 2.0f) != 0.0f);
    }
    DrawCorners(canvas, seconds);

    const Box heading = {kColumnLeft + kLabelIndent, kRowsTop, kColumnRight - kValueIndent, kRowsTop + kHeadingHeight};
    if (page == Page::Work && job)
        DrawWork(canvas);
    else if (page == Page::Packing)
        canvas.Text(!isRepacking ? "The assets are unpacked. Do you want to pack them again, the way denut loads them fastest?"
                    : hasPacks   ? "The assets are packed. How do you want to pack them again?"
                                 : "The assets are installed, but not packed. How do you want to pack them?",
                    kTextSize, heading, TextPlace::Paragraph, kWhite);
    else if (page == Page::Done)
        canvas.Text(std::format("Done. The game's files are in {}", Utf8(options.out)), kTextSize, heading,
                    TextPlace::Paragraph, kWhite);

    const std::vector<Row> rows = Rows();
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const Row& row = rows[i];
        const Box box = RowBox(i);
        if (i == selected)
        {
            const float middle = (box.top + box.bottom) / 2.0f;
            const float left = box.left + kArrowSize;
            canvas.Fill(box, kRound, kHighlight);
            canvas.Triangle({left, middle - kArrowSize}, {left, middle + kArrowSize}, {left + kArrowSize * 1.6f, middle},
                            kWhite);
        }
        const Box text = {box.left + kLabelIndent, box.top, box.right - kValueIndent, box.bottom};
        canvas.Text(row.label, kTextSize, text, TextPlace::Left, row.isEnabled ? kWhite : kDim);
        const float size = row.isPath ? kSmallTextSize : kTextSize;
        const float room = text.right - text.left - canvas.TextWidth(row.label, kTextSize) - kGap;
        canvas.Text(Fit(canvas, row.value, size, room), size, text, TextPlace::Right, row.isNeeded ? kNeeded : kWhite);
    }

    Box under = {kColumnLeft + kLabelIndent, RowBox(rows.size()).top + kGap, kColumnRight - kValueIndent, visible.bottom};
    canvas.Text(rows[std::min(selected, rows.size() - 1)].about, kSmallTextSize, under, TextPlace::Paragraph, kWhite);
    under.top += kAboutHeight;
    canvas.Text(message, kSmallTextSize, under, TextPlace::Paragraph, isMessageBad ? kBad : kNeeded);
}
} // namespace install
