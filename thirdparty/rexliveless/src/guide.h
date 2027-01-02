#pragma once
// SolarCookies' Xbox 360 style Guide (accounts, friends, notifications, achievements), without its ReXGlue parts: what
// it needs of the game comes through Config. It draws with an ImGui context that its host makes.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "input.h"

struct ImFontAtlas;

namespace rexglue_guide {

using TextureId = uint64_t;  // the host's, also what ImGui draws carry; 0 for none

// One of the game's achievements.
struct Achievement {
  uint32_t id = 0;
  std::string label;
  std::string description;  // once it's unlocked
  std::string unachieved;   // before that
  uint32_t gamerscore = 0;
  bool unlocked = false;
  int64_t unlock_time = 0;  // unix seconds, 0 when it isn't known
};

// One of the game's leaderboards, and what's on it.
struct Leaderboard {
  uint32_t id = 0;
  std::string name;
  std::string sub;  // what it belongs to, such as a world
};
struct LeaderboardRow {
  uint32_t rank = 0;
  uint64_t xuid = 0;
  std::string gamertag;
  std::string score;
};
struct LeaderboardRead {
  bool loading = false;  // not read yet
  bool failed = false;
  uint32_t total = 0;  // players on it
  std::vector<LeaderboardRow> rows;
};

struct GameResult {
  bool ok = true;
  std::string error;
};

// A request for text: what the Guide asks for (gamertags, passwords, messages).
struct TextInput {
  std::string title;
  std::string description;
  std::string text;  // starting text
  bool masked = false;
  size_t max_length = 32;  // characters
};
// Called exactly once, on any thread: the text, or nullopt if cancelled.
using TextInputDone = std::function<void(std::optional<std::string>)>;

// Everything is called on the Guide's drawing thread.
struct Config {
  // Shown on the Games & Apps blade.
  std::string title_name;
  uint32_t title_id = 0;
  // What friends see while the game runs. Empty = the title's name.
  std::string presence;
  // Where the signed-in account is remembered.
  std::filesystem::path data_dir;
  // Textures of RGBA pixels, for the Guide's icons and pictures.
  std::function<TextureId(uint32_t width, uint32_t height, const uint8_t* rgba)> create_texture;
  std::function<void(TextureId)> destroy_texture;
  // A controller (0-3) as it is now; false when it isn't there.
  std::function<bool(int controller, PadState* state, PadStyle* style)> pad;
  std::function<std::vector<Achievement>()> achievements;
  // An achievement's picture file (PNG), or empty. Called on the thread for files.
  std::function<std::string(uint32_t id)> achievement_image;
  // Does work on the game's thread for files, in the order given. Unset: the
  // Guide has a thread of its own for them.
  std::function<void(std::function<void()>)> on_disk_thread;
  // The game's leaderboards, and one of them as last read; the call keeps it
  // fresh, so it's called each frame the page is up.
  std::function<std::vector<Leaderboard>()> leaderboards;
  std::function<LeaderboardRead(uint32_t id)> leaderboard;
  // How a leaderboard's rating reads, such as a time.
  std::function<std::string(uint32_t id, int64_t rating)> leaderboard_score;
  // The game should hold its input while the Guide has it.
  std::function<void(bool held)> hold_input;
  // Told when the player signs in or out, or their account is renamed.
  std::function<void()> account_changed;
  // Why signing in or out can't be done now, e.g. in an online game; empty when it can.
  std::function<std::string()> account_locked;
  // The session a friend can be invited to, or empty.
  std::function<std::string()> hosted_session;
  std::function<void(const std::string& gamertag, const std::string& session, std::function<void(const GameResult&)>)>
      send_invite;
  // Joins the session of an invite.
  std::function<void(const std::string& session, uint64_t inviter, std::function<void(const GameResult&)>)>
      accept_invite;
  // The gamertag of a player in the game's sessions, or empty.
  std::function<std::string(uint64_t xuid)> gamertag_of;
  // Adds "Quit Game" to the Settings blade when set.
  std::function<void()> on_quit;
  // The sign-in screen waits for this at startup, e.g. until a launcher closes.
  std::function<bool()> ready_for_sign_in;
  // Optional: whether the sign-in screen opens by itself at startup when no
  // account is remembered. Unset: it does. Either way the Guide button and the
  // title's own sign-in prompt open it.
  std::function<bool()> sign_in_at_startup;
  // The app's own on-screen keyboard, used for the Guide's text entry when set;
  // otherwise the Guide draws its own.
  std::function<void(const TextInput&, TextInputDone)> show_keyboard;
  // The player (user index 0-3) a controller is, by the user index the title
  // reads it with (XInputGetState), or -1 for none. The Guide opens for the
  // player whose controller pressed the Guide button, with that player's
  // account. Unset: the same index.
  std::function<int(int controller)> player_for_controller;
  // Optional, called each frame the Guide is up: the game's frame blurred by a
  // Gaussian of `sigma` window pixels, and the part of it on screen (uv: u0,
  // v0, u1, v1); 0 when there's none. Unset, the game is just darkened.
  std::function<TextureId(float sigma, float uv[4])> blurred_game_frame;
};

// Adds a line to Settings > Credits. Call before or after Install; credits show
// in the order added, followed by the Guide's own.
void AddCredit(std::string who, std::string what);

// Adds the Guide's fonts, to the atlas of its ImGui context.
void ConfigureFonts(ImFontAtlas* atlas);

// Creates the Guide. Reads the remembered account, so the player has it from then on.
void Install(Config config);

// One frame of the Guide, between ImGui's NewFrame and Render.
void Draw();

void Shutdown();

// Opens the Guide for player 1, or closes it when it's up. Any thread.
void Toggle();
// Opens the Guide on the game's achievements; `closed` runs once it's gone. Any thread.
void ShowAchievements(std::function<void()> closed);
// The same with the sign-in screen, and with a player's gamer card.
void ShowSignIn(std::function<void()> closed);
void ShowGamercard(uint64_t xuid, std::function<void()> closed);
// The popup of an achievement that was just unlocked. Any thread.
void AchievementUnlocked(uint32_t id);
// Where popups show: XNOTIFYUI_POS (1 top, 2 bottom, 4 left, 8 right, else centred). Any thread.
void SetToastPosition(uint32_t position);

// True while the Guide or the sign-in screen is up; game input should be held.
bool IsOpen();

// True when a player (user index 0-3) has a Guide account signed in. Any
// thread.
bool SignedIn(int user);

// App menus -------------------------------------------------------------------
//
// A menu of the app's own, drawn the way the Guide is (its rows, switches,
// sliders and theme). Attached, it's a blade of the Guide's, at the far left or
// far right of its own; detached, a window over the game.
//
//   rexglue_guide::AddMenu({.id = "camera", .title = "Camera", .build = [](rexglue_guide::Menu& m) {
//     m.Toggle("Mirror", &mirror);
//     if (m.Button("Take Picture")) TakePicture();
//   }});

enum class MenuPlace { kLeftBlade, kRightBlade, kDetached };

// Where a detached menu sits on the screen.
enum class MenuAnchor { kTopLeft, kTop, kTopRight, kLeft, kCenter, kRight, kBottomLeft, kBottom, kBottomRight };

// A detached menu's window. Sizes and offsets are pixels at 1080p, scaled with
// the screen as the Guide is.
struct MenuWindow {
  float width = 620.0f, height = 720.0f;
  MenuAnchor anchor = MenuAnchor::kCenter;
  float x = 0.0f, y = 0.0f;  // from the anchor: right and down
  // The title down a strip on the left, under the icon, as on a blade; false:
  // across the top.
  bool strip = false;
  // Its title drags it about (until the game closes).
  bool movable = true;
  // While it's open, the game's input is held (IsOpen() is true) and the pad
  // and keys work it; otherwise only the mouse does, and the game plays on.
  bool hold_input = false;
};

class Menu;

struct MenuDef {
  std::string id;     // unique; what ShowMenu calls it
  std::string title;  // the blade's label, or the window's title
  MenuPlace place = MenuPlace::kRightBlade;
  MenuWindow window;  // kDetached
  // Optional: a PNG or JPEG for the blade's strip (and a strip window's), drawn
  // in the theme's text colour: white on transparent. Without one, the title's
  // first letter.
  std::string icon;
  // What's on it, called each frame it's shown, on the Guide's drawing thread.
  // As in ImGui, each call returns what the player did with it last.
  std::function<void(Menu&)> build;
};

// Adds a menu. Call before or after Install; blades are placed in the order
// added, each the next one out on its side.
void AddMenu(MenuDef menu);
// Detached: opens or closes its window. Attached: opens the Guide on its blade,
// or closes the Guide if it's there. Any thread.
void ShowMenu(std::string_view id, bool show = true);
void ToggleMenu(std::string_view id);
// Its window is open, or the Guide is on its blade. Any thread.
bool MenuShown(std::string_view id);

// What a menu's build function puts on it, top to bottom. Labels are what the
// rows say; anything after "##" in one isn't shown, and only tells rows with
// the same words apart. After "###", that part alone tells the row apart, so
// its words can change and it stays the same row (as in ImGui).
class Menu {
 public:
  enum class Tone { kNormal, kDim, kError };

  // How a Button or Page row looks past its label.
  struct Look {
    std::string detail;  // small caps on the right
    std::string sub;     // a second line under the label; makes the row tall
    // A picture on the left, asked for only while the row is on screen, so a
    // long list of downloaded icons fetches only what's seen. Null while
    // there's none yet; setting *loading shows a spinner in its place.
    std::function<TextureId(bool* loading)> icon;
    bool icon_dim = false;
    // Greyed, and choosing it does nothing. The row keeps its place, so rows
    // below it don't move under the player's selection.
    bool disabled = false;
  };

  // A row that does something: true the frame it's chosen.
  bool Button(std::string_view label, std::string_view detail = {});
  bool Button(std::string_view label, const Look& look);
  // On or off, shown as a switch. True when it changed.
  bool Toggle(std::string_view label, bool* value);
  // One of `options`: left and right step through them, choosing it lists them
  // (with a search when there are many). True when it changed.
  bool Choice(std::string_view label, int* index, const std::vector<std::string>& options);
  // A whole number in [min, max]: left and right step it, choosing it types one
  // in. True when it changed.
  bool Number(std::string_view label, int* value, int min, int max, int step = 1);
  // A value in [min, max] on a slider; `format` (printf) shows it.
  bool Slider(std::string_view label, float* value, float min, float max, float step = 0.0f,
              const char* format = "%.2f");
  // Text, typed in with the keyboard; shown under the label.
  bool TextField(std::string_view label, std::string* text, size_t max_length = 32);
  // A row that opens a page of its own: `build` says what's on it, and is
  // called only while it's shown.
  void Page(std::string_view label, const std::function<void(Menu&)>& build, std::string_view detail = {});
  void Page(std::string_view label, const std::function<void(Menu&)>& build, const Look& look);

  // Buttons side by side in one row: left and right pick one. A button with a
  // page opens it; the one chosen without one, or -1.
  struct BarButton {
    std::string label;
    std::function<void(Menu&)> page;
  };
  int Bar(std::string_view label, const std::vector<BarButton>& buttons);

  // One thing in a Lists row.
  struct Item {
    std::string id;  // what tells it apart, and what an action names
    std::string label;
    std::string sub;  // a second line
    std::function<TextureId(bool* loading)> icon;  // as Look::icon
    // What choosing it opens, titled with its label; without one, choosing it
    // is a kOpen action.
    std::function<void(Menu&)> page;
  };
  struct ListsDef {
    std::string left_title, right_title;
    std::vector<Item> left, right;  // the right in its order; the left as the app sorts it
    // What sending a thing across does, for the button legend: from the left
    // (such as "Enable") and from the right ("Disable").
    std::string to_right = "Move Across", to_left = "Move Across";
  };
  struct ListsAction {
    enum class Kind { kNone, kOpen, kMove };
    Kind kind = Kind::kNone;
    std::string id;
    int list = 0;   // kMove: where it goes, 0 the left list and 1 the right
    int index = 0;  // kMove: its place there
  };
  // Two lists side by side, as on a game's pack screen: things go from one to
  // the other, and the right one's order can be changed. It fills the page
  // below the rows before it, each list scrolling on its own. Up and down move
  // in a list, left and right between them; A opens a thing (its page, or a
  // kOpen action), X sends it across, and Y picks it up, to be carried up,
  // down or across until it's put down. The mouse gets arrows on the thing
  // under it. What the player did, for the app to do to its own lists; the row
  // already shows it done.
  ListsAction Lists(std::string_view label, const ListsDef& lists);

  // Rows that aren't picked: a heading, wrapped text, and a picture as wide as
  // the menu (a texture of Config::create_texture's; 0 shows its place),
  // width over height, no taller than max_height (pixels at 1080p).
  void Header(std::string_view text);
  void Text(std::string_view text, Tone tone = Tone::kNormal);
  void Image(TextureId texture, float aspect, float max_height = 360.0f);
  // How far something has got: the label and detail over a bar, `fraction`
  // (0..1) of it filled. Below 0, it's under way but how far isn't known, and
  // a stripe sweeps along the bar.
  void Progress(std::string_view label, float fraction, std::string_view detail = {});
  // Goes back a page once it's built; at the first, closes the window (or the
  // Guide).
  void Back();
  bool detached() const;

  struct State;
  explicit Menu(State* state) : state_(state) {}

 private:
  State* state_;
};

}  // namespace rexglue_guide
