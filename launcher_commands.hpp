#pragma once
#include "download_service.hpp"
#include <array>
#include <string>
#include <string_view>
#include <vector>
namespace kalwer {
// Shared command catalog and process-independent popup content for both hosts.
struct PopupDocument { std::string title, body; };
struct Command { std::string_view name, description, replacement; };
inline constexpr std::array commands = {
    Command{"/help", "Commands and keyboard shortcuts", ""},
    Command{"/kar-import", "Install Kar artwork: /kar-import <path to art.karp>", ""},
    Command{"/wad-import", "Install a Doom-compatible WAD: /wad-import <path>", ""},
    Command{"/wemote", "Search and copy emoticons", "/wemote "},
    Command{"/wssh", "Search SSH hosts and connect", "/wssh "},
    Command{"/games", "All games and permanent unlocks", ""},
    Command{"/tetris", "Falling blocks, line clears and ghost piece", ""},
    Command{"/breakout", "Paddle, ball and three brick boards", ""},
    Command{"/kar", "Native arcade phone racing", ""},
    Command{"/memes", "Browse memes.aridlin.pl and upload memes", ""},
    Command{"/binup", "Upload files or text and copy Binup links", ""},
    Command{video_download::command, "Download MP4 or MP3: /ytdownload [URL]", ""},
    Command{video_download::server_command, "Set the video download server", ""},
    Command{"/file", "Browse files with thumbnails, preview and bookmarks: /file [path]", ""},
    Command{"/fred", "Fred: native Spectrum port in a larger popup", ""},
    Command{"/koom", "Doom-compatible Freedoom player", ""},
    Command{"/snake", "Play native Snake (pauses when unfocused)", ""},
    Command{"/minesweeper", "Play native Minesweeper", ""},
    Command{"/peggle", "Play native peg-and-ball arcade", ""},
    Command{"/pvz", "Garden Defense: plants, zombies and waves", ""},
    Command{"/chess", "Chess versus the computer or a friend", ""},
    Command{"/shop", "Spend koins on minigame unlocks", ""},
    Command{"/koins", "Your permanent koins and wins", ""},
    Command{"/malcip", "Toggle the MALCIP cinematic desktop overlay", ""},
 #ifdef _WIN32
    Command{"/categories", "Manage app groups", ""},
 #endif
    Command{"/config", "Appearance and configuration", ""},
    Command{"/config-save", "Save appearance preset", ""},
    Command{"/config-load", "Restore appearance preset", ""},
    Command{"/files", "Search indexed files and folders", ":"},
    Command{"/apps", "Search applications", ""},
    Command{"/web", "Search the web", "? "},
    Command{"/terminal", "Run a shell command", "> "},
#ifdef __linux__
    Command{"/avaibility", "Choose your availability", ""},
    Command{"/manualpaste", "Type clipboard text after 3 seconds (Esc cancels)", ""},
    Command{"/delaypress", "Schedule input: /delaypress enter 20s or /delaypress mouse1 20s (Esc cancels)", ""},
#endif
    Command{"/jobs", "Show background commands", "<"},
    Command{"/index", "System-wide file index status", ""},
    Command{"/index-setup", "Set up the system file indexer", ""},
    Command{"/reindex", "Refresh the file index now", ""},
    Command{"/updates", "Update status and running version", ""},
    Command{"/about", "About Kalwer", ""},
    Command{"/settings", "Open settings", ""},
    Command{"/exit", "Quit Kalwer", ""},
};
inline std::vector<const Command*> matching_commands(std::string prefix, bool availability_enabled=false) {
    for (auto& c : prefix) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    std::vector<const Command*> matches;
    static const Command secret{"/doom","Koom",""};
    static const Command unlock{"/unlockall","Unlock games",""};
    if(prefix=="/unlockall"){matches.push_back(&unlock);return matches;}
    if(prefix=="/doom"){matches.push_back(&secret);return matches;}
    if (!prefix.empty() && prefix.front() == '/')
        for (const auto& command : commands) if ((availability_enabled || command.name!="/avaibility") && (command.name.starts_with(prefix) || ((command.name=="/delaypress" || command.name=="/file" || command.name=="/wad-import" || command.name=="/kar-import" || command.name==video_download::command || command.name==video_download::server_command) && prefix.starts_with(std::string(command.name)+" ")))) {
            if(command.name==prefix)matches.insert(matches.begin(),&command);
            else matches.push_back(&command);
        }
    return matches;
}
inline PopupDocument help(bool availability_enabled=false) {
    PopupDocument result{"KALWER HELP", "SEARCH MODES\nText: apps    &category: app groups    :text: files\n> command: shell    ? text: web\n< : background jobs    + : Unicode\n\nCOMMANDS\n"};
    for (const auto& command : commands) if (availability_enabled || command.name!="/avaibility") result.body += std::string(command.name) + "  " + std::string(command.description) + "\n";
    result.body += "\nKEYBOARD\nTab: accept suggestion\nUp/Down: choose result\nEnter: open/run    Esc: close\nCtrl+Enter: sudo / administrator\nShift+Enter: multiline input\nAlt+Enter: favorite app\n\nFiles: system-wide names and paths.\nWindows: Everything; Linux: plocate.\n/index: status    /index-setup: setup.\nPopup: select/copy text; scroll to read.\nCtrl+Shift+C: copy all popup text.\n";
    return result;
}
inline PopupDocument about() { return {"ABOUT KALWER", "Kalwer\nResident application and file launcher.\n\nLinux and Windows share commands and\nnative system-wide file indexes.\n\nType /help for commands and shortcuts.\n"}; }
}
