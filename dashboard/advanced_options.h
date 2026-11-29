#pragma once

#include "../config/ft_conf.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/socket.h>
#include <sys/wait.h>

struct AdvancedOption {
    std::string tab, key, label, fallback, input;

    std::vector<std::string> Choices() const {
        std::vector<std::string> values;
        if (input.find('|') == std::string::npos) return values;
        std::istringstream list(input);
        for (std::string value; std::getline(list, value, '|');) values.push_back(value);
        return values;
    }
};

struct AdvancedOptions {
    bool open = false;
    std::string pending, error, savedMessage, editing;
    std::vector<std::string> tabs;
    std::vector<AdvancedOption> options;
    size_t tab = 0;

    ~AdvancedOptions() { Disconnect(); }

    void Open(const std::filesystem::path &root, const std::string &cli) {
        open = true;
        tab = 0;
        error.clear();
        savedMessage.clear();
        options.clear();
        tabs.clear();
        const auto config = root / "config";
        const auto defaults = ft_conf::Read((config / "default.conf").string());
        std::ifstream table(config / "advanced-options.tsv");
        for (std::string line; std::getline(table, line);) {
            if (line.empty() || line.front() == '#') continue;
            std::istringstream fields(line);
            AdvancedOption option;
            if (!std::getline(fields, option.tab, '\t') || !std::getline(fields, option.key, '\t') ||
                !std::getline(fields, option.label, '\t') || !std::getline(fields, option.fallback, '\t') ||
                !std::getline(fields, option.input, '\t')) continue;
            if (const auto it = defaults.find(option.key); it != defaults.end()) option.fallback = it->second;
            if (std::find(tabs.begin(), tabs.end(), option.tab) == tabs.end()) tabs.push_back(option.tab);
            options.push_back(std::move(option));
        }
        if (options.empty()) { error = "Advanced options are unavailable."; return; }
        int ends[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
            error = "Could not start the preview.";
            return;
        }
        child_ = fork();
        if (child_ == 0) {
            close(ends[0]);
            if (dup2(ends[1], STDIN_FILENO) < 0 || dup2(ends[1], STDOUT_FILENO) < 0) _exit(127);
            if (ends[1] > STDOUT_FILENO) close(ends[1]);
            execl(cli.c_str(), cli.c_str(), "advanced-session", static_cast<char *>(nullptr));
            _exit(127);
        }
        close(ends[1]);
        if (child_ < 0) {
            close(ends[0]);
            error = "Could not start the preview.";
            return;
        }
        fd_ = ends[0];
        pending = "open";
        Refresh();
    }

    bool Connected() const { return fd_ >= 0; }
    bool StartingAllowed() const { return child_ <= 0; }

    std::vector<const AdvancedOption *> Rows() const {
        std::vector<const AdvancedOption *> rows;
        if (tab < tabs.size())
            for (const auto &option : options) if (option.tab == tabs[tab]) rows.push_back(&option);
        return rows;
    }

    std::string Value(const AdvancedOption &option) const {
        if (const auto queued = queued_.find(option.key); queued != queued_.end()) return queued->second;
        const auto value = values_.find(option.key);
        return value == values_.end() ? option.fallback : value->second;
    }

    bool HasQueuedPreview() const { return !queued_.empty(); }

    void QueuePreview(const std::string &key, std::string value) {
        if (!Connected() || !pending.empty()) return;
        queued_[key] = std::move(value);
        previewAt_ = std::max(std::chrono::steady_clock::now() + std::chrono::milliseconds(750), nextPreview_);
        error.clear();
        savedMessage.clear();
    }

    void Save() {
        if (queued_.empty()) Send("save");
        else {
            saveAfterPreview_ = true;
            SendPreview();
        }
    }

    void Reset() {
        queued_.clear();
        Send("reset");
    }

    void Send(const std::string &command, std::string arguments = {}) {
        if (!Connected() || !pending.empty()) return;
        const std::string message = command + arguments + "\n";
        size_t sent = 0;
        while (sent < message.size()) {
            const ssize_t count = send(fd_, message.data() + sent, message.size() - sent, MSG_NOSIGNAL);
            if (count > 0) sent += static_cast<size_t>(count);
            else if (count == 0 || errno != EINTR) { LostConnection(); return; }
        }
        pending = command;
        error.clear();
        savedMessage.clear();
    }

    void Cancel() {
        queued_.clear();
        if (Connected()) Send("cancel");
        else open = false;
    }

    bool Poll() {
        if (!Connected() && child_ > 0) {
            if (waitpid(child_, nullptr, WNOHANG) == child_) child_ = -1;
        }
        if (!Connected()) return false;
        if (pending.empty() && editing.empty() && !queued_.empty() && std::chrono::steady_clock::now() >= previewAt_) {
            SendPreview();
            return true;
        }
        char buf[256];
        const ssize_t count = recv(fd_, buf, sizeof buf, MSG_DONTWAIT);
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return false;
        if (count <= 0) { LostConnection(); return true; }
        received_.append(buf, static_cast<size_t>(count));
        const auto end = received_.find('\n');
        if (end == std::string::npos) return false;
        const auto reply = received_.substr(0, end);
        received_.erase(0, end + 1);
        if (reply == "ok") {
            Refresh();
            if (pending == "save") savedMessage = "Saved.";
            if (pending == "reset") savedMessage = "Defaults are active in preview. Select Save to keep them.";
            if (pending == "cancel") {
                open = false;
                Disconnect();
            }
        } else {
            error = reply.rfind("error\t", 0) == 0 ? reply.substr(6) : "Could not apply the preview.";
        }
        const bool save = pending == "preview" && saveAfterPreview_ && reply == "ok";
        if (pending == "preview") queued_.clear();
        pending.clear();
        saveAfterPreview_ = false;
        if (save) Send("save");
        return true;
    }

private:
    int fd_ = -1;
    pid_t child_ = -1;
    std::map<std::string, std::string> values_;
    std::map<std::string, std::string> queued_;
    std::chrono::steady_clock::time_point previewAt_{};
    std::chrono::steady_clock::time_point nextPreview_{};
    bool saveAfterPreview_ = false;
    std::string received_;

    void Refresh() {
        values_ = ft_conf::Read();
        for (const auto &[key, value] : ft_conf::Read(ft_conf::PreviewPath())) values_[key] = value;
    }

    void SendPreview() {
        std::string arguments;
        for (const auto &[key, value] : queued_) arguments += "\t" + key + "\t" + value;
        Send("preview", arguments);
        nextPreview_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    }

    void Disconnect() {
        if (Connected()) close(fd_); // EOF restores saved settings, including after an overlay crash.
        fd_ = -1;
        received_.clear();
        queued_.clear();
        saveAfterPreview_ = false;
    }

    void LostConnection() {
        Disconnect();
        pending.clear();
        error = "The preview disconnected.";
    }
};
