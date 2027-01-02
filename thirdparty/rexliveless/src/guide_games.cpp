// Achievements, played games and what the Guide reports about the title.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "guide_dialog.h"

namespace rexglue_guide {

using namespace ui;
using assets::Sound;

namespace {

std::span<const uint8_t> BytesOf(const std::string& file) {
  return {reinterpret_cast<const uint8_t*>(file.data()), file.size()};
}

// On the thread for files.
std::string ReadImage(const std::function<std::string(uint32_t)>& path_of, uint32_t id) {
  const std::string path = path_of(id);
  return path.empty() ? std::string() : ReadFile(std::filesystem::path(reinterpret_cast<const char8_t*>(path.c_str())));
}

}  // namespace

void GuideDialog::AchievementsRows(std::vector<Row>& rows, Page&) {
  std::vector<Achievement> list = config_.achievements ? config_.achievements() : std::vector<Achievement>();
  std::stable_sort(list.begin(), list.end(),
                   [](const Achievement& a, const Achievement& b) { return a.unlocked > b.unlocked; });
  for (const Achievement& a : list) {
    rows.push_back({.label = a.label,
                    .sub = a.unlocked || a.unachieved.empty() ? a.description : a.unachieved,
                    .detail = std::to_string(a.gamerscore) + " G",
                    .lazy_icon = [this, id = a.id](bool*) { return AchievementIcon(id); },
                    .icon_dim = !a.unlocked});
  }
  if (rows.empty()) rows.push_back({.label = "This game has no achievements", .disabled = true});
}

std::string GuideDialog::CurrentTitleId() const {
  char title_id[9];
  std::snprintf(title_id, sizeof(title_id), "%08X", config_.title_id);
  return title_id;
}

ImTextureID GuideDialog::GameIcon(const std::string& title_id, int64_t version, bool* loading) {
  if (loading) *loading = false;
  if (version < 0) {
    const TitleInfo* t = backend_->title(title_id);
    version = t ? t->icon : 0;
  }
  if (!version) {
    // No icon from an admin: the game's own tile from the Gamerpic Database,
    // which has its title ids in lowercase.
    std::string id = title_id;
    std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return GameGamerpicTexture(id, "8000", false, loading);
  }
  const std::string key = "game_icon:" + title_id + "_" + std::to_string(version);
  if (!textures_.Has(key)) {
    const std::string file = backend_->TitleIcon(title_id, version);
    if (!file.empty()) textures_.Picture(key, BytesOf(file));
  }
  if (loading) *loading = !textures_.Has(key) || textures_.Making(key);
  return textures_.Find(key);
}

namespace {

// How long a profile's games stay as read before a page showing them reads
// them again.
constexpr float kProfileRefresh = 30.0f;

std::string AchievementCount(uint32_t unlocked, uint32_t total) {
  return std::to_string(unlocked) + (total ? " of " + std::to_string(total) : "") +
         (total == 1 || (!total && unlocked == 1) ? " achievement" : " achievements");
}

}  // namespace

void GuideDialog::PlayerGamesRows(std::vector<Row>& rows, Page& page) {
  const std::string gamertag = page.arg;
  auto& f = player_games_[gamertag];
  if (!f.loading && time_ - f.at >= kProfileRefresh) {
    f.loading = true;
    backend_->PlayerGames(gamertag, [this, gamertag](const Result& r, std::vector<PlayedGame> games) {
      auto& g = player_games_[gamertag];
      g.loading = false;
      g.at = time_;
      g.error = r.ok ? "" : r.error;
      if (r.ok) g.value = std::move(games);
    });
  }
  if (f.at < -999.0f) {
    rows.push_back({.label = "Loading...", .disabled = true});
    return;
  }
  if (!f.error.empty() && f.value.empty()) {
    rows.push_back({.label = "Couldn't load the games", .sub = f.error, .disabled = true});
    return;
  }
  for (const PlayedGame& g : f.value) {
    rows.push_back({.label = g.name,
                    .sub = AchievementCount(g.achievements, g.achievements_total) + "  -  " + TimeAgo(g.last_played),
                    .detail = std::to_string(g.gamerscore) +
                              (g.gamerscore_total ? " / " + std::to_string(g.gamerscore_total) : "") + " G",
                    .lazy_icon = [this, id = g.title_id, v = g.icon](bool* loading) { return GameIcon(id, v, loading); },
                    .activate = [this, gamertag, g] {
                      Push({PageKind::kPlayerGame, g.name, gamertag + "|" + g.title_id});
                    }});
  }
  if (rows.empty()) rows.push_back({.label = "No games played yet", .disabled = true});
}

void GuideDialog::PlayerGameRows(std::vector<Row>& rows, Page& page) {
  const size_t bar = page.arg.find('|');
  const std::string gamertag = page.arg.substr(0, bar);
  const std::string title_id = bar == std::string::npos ? "" : page.arg.substr(bar + 1);
  auto& f = player_game_[page.arg];
  if (!f.loading && time_ - f.at >= kProfileRefresh) {
    f.loading = true;
    backend_->PlayerGame(gamertag, title_id, [this, key = page.arg](const Result& r, PlayedGameDetail detail) {
      auto& g = player_game_[key];
      g.loading = false;
      g.at = time_;
      g.error = r.ok ? "" : r.error;
      if (r.ok) g.value = std::move(detail);
    });
  }
  if (f.at < -999.0f) {
    rows.push_back({.label = "Loading...", .disabled = true});
    return;
  }
  if (!f.error.empty() && f.value.achievements.empty() && f.value.boards.empty()) {
    rows.push_back({.label = "Couldn't load the game", .sub = f.error, .disabled = true});
    return;
  }
  // The game running here has its achievements' pictures and descriptions;
  // others have only what the server keeps.
  std::map<uint32_t, Achievement> local;
  if (title_id == CurrentTitleId() && config_.achievements) {
    for (Achievement& a : config_.achievements()) local[a.id] = std::move(a);
  }
  const bool running = title_id == CurrentTitleId();
  for (const BoardPlace& b : f.value.boards) {
    const int64_t rating = std::llround(b.rating);
    Row row{.label = b.name,
            .sub = "#" + std::to_string(b.rank) + " of " + std::to_string(b.total),
            .detail = running && config_.leaderboard_score ? config_.leaderboard_score(b.id, rating) : FormatScore(rating),
            .glyph = Glyph::kPeople};
    if (running && config_.leaderboard) {
      row.activate = [this, b] { Push({PageKind::kLeaderboard, b.name, std::to_string(b.id)}); };
    }
    rows.push_back(std::move(row));
  }
  for (const AchievementRecord& a : f.value.achievements) {
    Row row{.label = a.label, .sub = "Unlocked " + TimeAgo(a.unlocked), .detail = std::to_string(a.gamerscore) + " G"};
    if (auto it = local.find(a.id); it != local.end()) {
      row.lazy_icon = [this, id = a.id](bool*) { return AchievementIcon(id); };
      if (!it->second.description.empty()) row.sub = it->second.description;
    } else if (a.icon) {
      // From the server (an admin's Guide gave it the game's icons).
      row.lazy_icon = [this, title_id, id = a.id, v = a.icon](bool* loading) {
        return RemoteAchievementIcon(title_id, id, v, loading);
      };
    } else {
      row.glyph = Glyph::kTrophy;
    }
    rows.push_back(std::move(row));
  }
  if (rows.empty()) rows.push_back({.label = "Nothing unlocked or ranked yet", .disabled = true});
}

std::string GuideDialog::PlayerGameSummary(const Page& page) {
  const size_t bar = page.arg.find('|');
  if (bar == std::string::npos) return "";
  auto it = player_games_.find(page.arg.substr(0, bar));
  if (it == player_games_.end()) return "";
  for (const PlayedGame& g : it->second.value) {
    if (g.title_id != page.arg.substr(bar + 1)) continue;
    return AchievementCount(g.achievements, g.achievements_total) + "  -  " + std::to_string(g.gamerscore) +
           (g.gamerscore_total ? " of " + std::to_string(g.gamerscore_total) : "") + " G";
  }
  return "";
}

std::string GuideDialog::AchievementSummary() {
  if (!config_.achievements) return "";
  int total = 0, unlocked = 0;
  for (const Achievement& a : config_.achievements()) {
    ++total;
    unlocked += a.unlocked;
  }
  return total ? std::to_string(unlocked) + " of " + std::to_string(total) : "";
}

void GuideDialog::LeaderboardsRows(std::vector<Row>& rows, Page&) {
  for (const Leaderboard& b : config_.leaderboards ? config_.leaderboards() : std::vector<Leaderboard>()) {
    rows.push_back({.label = b.name, .sub = b.sub, .activate = [this, b] {
                      Push({PageKind::kLeaderboard, b.name, std::to_string(b.id)});
                    }});
  }
  if (rows.empty()) rows.push_back({.label = "This game has no leaderboards", .disabled = true});
}

LeaderboardRead GuideDialog::ReadLeaderboard(const Page& page) const {
  if (!config_.leaderboard) return {};
  return config_.leaderboard(uint32_t(std::strtoul(page.arg.c_str(), nullptr, 10)));
}

void GuideDialog::LeaderboardRows(std::vector<Row>& rows, Page& page) {
  const LeaderboardRead board = ReadLeaderboard(page);
  if (board.loading) {
    rows.push_back({.label = "Loading...", .disabled = true});
    return;
  }
  if (board.failed) {
    rows.push_back({.label = "Couldn't reach RexLiveless", .sub = "Try again in a moment.", .disabled = true});
    return;
  }
  const uint64_t me = backend_->me().xuid;
  for (const LeaderboardRow& r : board.rows) {
    const bool mine = r.xuid == me;
    rows.push_back({.label = std::to_string(r.rank) + ".  " + r.gamertag,
                    .detail = r.score,
                    .unread = mine,
                    .activate = [this, gt = r.gamertag, mine] { Push({PageKind::kGamercard, mine ? "Profile" : gt, gt}); }});
  }
  if (rows.empty()) rows.push_back({.label = "No scores yet", .sub = "Be the first on this leaderboard.", .disabled = true});
}

void GuideDialog::ShowTitleAchievements() {
  Page page{PageKind::kAchievements, config_.title_name};
  if (screen_ == Screen::kGuide && !closing_) {
    if (Current().kind != PageKind::kAchievements) Push(std::move(page));
    return;
  }
  OpenFor(0, -1);
  blade_ = BladeOf(kGamesBlade);
  stacks_[size_t(blade_)] = {std::move(page)};
}

void GuideDialog::AchievementUnlocked(uint32_t id) {
  std::lock_guard lock(unlock_mutex_);
  unlocks_.push_back(id);
}

void GuideDialog::WatchAchievements() {
  std::vector<uint32_t> ids;
  {
    std::lock_guard lock(unlock_mutex_);
    ids.swap(unlocks_);
  }
  if (ids.empty() || !config_.achievements) return;
  const std::vector<Achievement> list = config_.achievements();
  for (uint32_t id : ids) {
    const auto a = std::find_if(list.begin(), list.end(), [id](const Achievement& e) { return e.id == id; });
    if (a == list.end()) continue;
    Toast t;
    t.achievement = id;
    t.glyph = Glyph::kTrophy;
    t.line1 = "Achievement unlocked";
    t.line2 = std::to_string(a->gamerscore) + "G - " + a->label;
    ShowToast(std::move(t));
  }
}

void GuideDialog::ReportTitle() {
  if (time_ - last_report_ < 5.0f) return;
  last_report_ = time_;
  const std::string title_id = CurrentTitleId();
  // Every player is playing; achievements are player 1's (the game's profile).
  for (auto& b : backends_) {
    if (b) b->SetTitle(title_id, config_.title_name, config_.presence.empty() ? config_.title_name : config_.presence);
  }
  Backend* player1 = backends_[0].get();
  if (!player1->signed_in() || !player1->connected() || !config_.achievements) return;
  // The game's name and achievement totals, for profiles and the server's list
  // of games (sent once a session).
  uint32_t achievements_total = 0, gamerscore_total = 0;
  std::vector<AchievementRecord> unlocked;
  for (const Achievement& a : config_.achievements()) {
    ++achievements_total;
    gamerscore_total += a.gamerscore;
    if (a.unlocked) unlocked.push_back({a.id, a.gamerscore, a.label, a.unlock_time ? a.unlock_time : int64_t(std::time(nullptr))});
  }
  player1->ReportTitleInfo(title_id, config_.title_name, achievements_total, gamerscore_total, {});
  UploadAchievementIcons(*player1, title_id);
  player1->ReportAchievements(title_id, unlocked);
}

ImTextureID GuideDialog::AchievementIcon(uint32_t id) {
  const std::string key = "achievement:" + std::to_string(id);
  if (config_.achievement_image && achievement_icons_read_.insert(id).second) {
    disk_.Do([this, key, id, path_of = config_.achievement_image]() -> Worker::Then {
      const std::string file = ReadImage(path_of, id);
      if (file.empty()) return {};
      return [this, key, file] { textures_.Picture(key, BytesOf(file)); };
    });
  }
  return textures_.Find(key);
}

// An admin's Guide gives the server the running game's achievement icons it
// hasn't got, so profiles show them to anyone (once a session).
void GuideDialog::UploadAchievementIcons(Backend& backend, const std::string& title_id) {
  if (!backend.is_admin() || achievement_icons_checked_ == title_id || !config_.achievement_image) return;
  achievement_icons_checked_ = title_id;
  backend.AchievementIconIds(title_id, [this, &backend, title_id](const Result& r, std::vector<uint32_t> have) {
    if (!r.ok) {
      achievement_icons_checked_.clear();  // again on a later report
      return;
    }
    for (const Achievement& a : config_.achievements()) {
      if (std::find(have.begin(), have.end(), a.id) != have.end()) continue;
      disk_.Do([&backend, title_id, id = a.id, path_of = config_.achievement_image]() -> Worker::Then {
        const std::string file = ReadImage(path_of, id);
        if (file.empty()) return {};
        return [&backend, title_id, id, file] { backend.UploadAchievementIcon(title_id, id, file, nullptr); };
      });
    }
  });
}

// Another player's achievement in a game the server has its icon for.
ImTextureID GuideDialog::RemoteAchievementIcon(const std::string& title_id, uint32_t id, int64_t version,
                                               bool* loading) {
  const std::string key = "ach:" + title_id + "/" + std::to_string(id) + "_" + std::to_string(version);
  if (!textures_.Has(key)) {
    const std::string file = backend_->AchievementIconImage(title_id, id, version);
    if (!file.empty()) textures_.Picture(key, BytesOf(file));
  }
  if (loading) *loading = !textures_.Has(key) || textures_.Making(key);
  return textures_.Find(key);
}

}  // namespace rexglue_guide
