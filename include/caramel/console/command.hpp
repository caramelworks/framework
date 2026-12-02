#pragma once
#include <algorithm>
#include <caramel/support/terminal.hpp>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace caramel::console {

// ---------------------------------------------------------------------------
// CommandDef — describes a command's arguments, options and flags.
// Passed to Command::setup() so users can bind member variables.
// ---------------------------------------------------------------------------
class CommandDef {
  public:
    struct ArgDef {
        std::string name;
        std::string description;
        std::string default_value;
        bool required = true;
        std::string *storage = nullptr;
    };
    struct OptDef {
        // Comma-separated alias list, e.g. "--count,-c" or just "--count"
        std::string flags;
        std::string description;
        std::string default_value;
        std::string *storage = nullptr;
    };
    struct FlagDef {
        std::string flags;
        std::string description;
        bool *storage = nullptr;
    };

    std::vector<ArgDef> args;
    std::vector<OptDef> opts;
    std::vector<FlagDef> flags;

    // ---------------------------------------------------------------------------
    // Positional argument — binds to a std::string member variable.
    // Call .optional("default") to make it optional with a default value.
    class ArgBuilder {
        ArgDef &def_;
      public:
        explicit ArgBuilder(ArgDef &d) : def_(d) {}
        ArgBuilder &optional(std::string default_val = "") {
            def_.required = false;
            def_.default_value = std::move(default_val);
            return *this;
        }
    };
    ArgBuilder add_argument(std::string name, std::string &storage,
                            std::string description = "") {
        args.push_back({std::move(name), std::move(description), "", true, &storage});
        return ArgBuilder(args.back());
    }

    // ---------------------------------------------------------------------------
    // Named option (--name value or --name=value), binds to a std::string member.
    // flags: comma-separated aliases, e.g. "--output,-o"
    void add_option(std::string flags_str, std::string &storage,
                    std::string description = "", std::string default_val = "") {
        opts.push_back({std::move(flags_str), std::move(description), std::move(default_val),
                        &storage});
    }

    // ---------------------------------------------------------------------------
    // Boolean flag (--verbose / -v), binds to a bool member.
    void add_flag(std::string flags_str, bool &storage, std::string description = "") {
        flags.push_back({std::move(flags_str), std::move(description), &storage});
    }

    // ---------------------------------------------------------------------------
    // Parse argv[offset..argc-1] according to the declared spec.
    // offset should point to the first user argument (after program name and
    // command name, so offset=2 when argv[1] is the command name).
    // Throws std::invalid_argument on unknown flags or missing required args.
    void parse(int argc, char **argv, int offset = 2) const {
        std::vector<bool> consumed(argc, false);
        for (int i = 0; i < offset; ++i)
            consumed[i] = true;

        // Helper: split "flags" string on ',' and return trimmed tokens.
        auto split = [](const std::string &s) {
            std::vector<std::string> result;
            std::stringstream ss(s);
            std::string token;
            while (std::getline(ss, token, ',')) {
                while (!token.empty() && token.front() == ' ') token.erase(0, 1);
                while (!token.empty() && token.back() == ' ') token.pop_back();
                if (!token.empty())
                    result.push_back(token);
            }
            return result;
        };

        // First pass: options and flags (anything starting with '-')
        for (int i = offset; i < argc; ++i) {
            std::string_view raw = argv[i];
            if (!raw.starts_with('-'))
                continue;

            bool matched = false;

            // Try options
            for (const auto &opt : opts) {
                auto aliases = split(opt.flags);
                for (const auto &alias : aliases) {
                    // "--name=value" form
                    if (raw.starts_with(alias + "=")) {
                        *opt.storage = std::string(raw.substr(alias.size() + 1));
                        consumed[i] = true;
                        matched = true;
                        break;
                    }
                    // "--name value" form
                    if (raw == alias && i + 1 < argc) {
                        *opt.storage = argv[i + 1];
                        consumed[i] = consumed[i + 1] = true;
                        ++i;
                        matched = true;
                        break;
                    }
                }
                if (matched) break;
            }
            if (matched) continue;

            // Try flags
            for (const auto &flag : flags) {
                auto aliases = split(flag.flags);
                for (const auto &alias : aliases) {
                    if (raw == alias) {
                        *flag.storage = true;
                        consumed[i] = true;
                        matched = true;
                        break;
                    }
                }
                if (matched) break;
            }
            if (matched) continue;

            // Unknown flag — report error
            throw std::invalid_argument(
                std::string("Unknown option: ") + std::string(raw));
        }

        // Second pass: positional arguments
        std::size_t arg_idx = 0;
        for (int i = offset; i < argc && arg_idx < args.size(); ++i) {
            if (!consumed[i]) {
                *args[arg_idx].storage = argv[i];
                consumed[i] = true;
                ++arg_idx;
            }
        }

        // Check for extra unconsumed positional tokens
        for (int i = offset; i < argc; ++i) {
            if (!consumed[i] && !std::string_view(argv[i]).starts_with('-')) {
                throw std::invalid_argument(
                    std::string("Unexpected argument: ") + argv[i]);
            }
        }

        // Apply defaults and validate required args
        for (std::size_t j = arg_idx; j < args.size(); ++j) {
            if (args[j].required)
                throw std::invalid_argument(
                    std::string("Missing required argument: <") + args[j].name + ">");
            *args[j].storage = args[j].default_value;
        }
        for (const auto &opt : opts) {
            if (opt.storage->empty())
                *opt.storage = opt.default_value;
        }
    }

    // Build a compact usage line: "name [--opt=...] [--flag] [<arg>]"
    std::string usage(std::string_view cmd_name) const {
        std::string out(cmd_name);
        for (const auto &f : flags) {
            auto comma = f.flags.find(',');
            out += " [" + (comma == std::string::npos ? f.flags : f.flags.substr(0, comma)) + "]";
        }
        for (const auto &o : opts) {
            auto comma = o.flags.find(',');
            auto alias = comma == std::string::npos ? o.flags : o.flags.substr(0, comma);
            out += " [" + alias + "=<" + alias.substr(alias.find_last_of('-') + 1) + ">]";
        }
        for (const auto &a : args)
            out += a.required ? " <" + a.name + ">" : " [<" + a.name + ">]";
        return out;
    }
};

// ---------------------------------------------------------------------------
// ProgressBar — simple terminal progress indicator.
// Renders [====>     ] current/total on a single line using \r.
// ---------------------------------------------------------------------------
class ProgressBar {
    size_t total_;
    size_t current_ = 0;
    std::ostream *out_;
    static constexpr int kBarWidth = 30;

    void render() {
        double frac = total_ > 0 ? static_cast<double>(current_) / total_ : 1.0;
        int filled = static_cast<int>(frac * kBarWidth);
        *out_ << '\r' << '[';
        for (int i = 0; i < kBarWidth; ++i)
            *out_ << (i < filled ? '=' : (i == filled && current_ < total_ ? '>' : ' '));
        *out_ << "] " << current_ << '/' << total_;
        out_->flush();
    }

  public:
    ProgressBar(size_t total, std::ostream &out) : total_(total), out_(&out) { render(); }

    void advance(size_t n = 1) {
        current_ = std::min(current_ + n, total_);
        render();
    }

    void finish() {
        current_ = total_;
        render();
        *out_ << '\n';
    }

    size_t current() const { return current_; }
    size_t total() const { return total_; }
};

// ---------------------------------------------------------------------------
// Command — base class for all application console commands.
// ---------------------------------------------------------------------------
class Command {
    std::ostream *out_ = &std::cout;
    std::ostream *err_ = &std::cerr;
    std::istream *in_ = &std::cin;

  public:
    // The command name as it appears on the CLI, e.g. "greet" or "app:inspire".
    virtual std::string name() const = 0;

    // One-line description shown in the help listing.
    virtual std::string description() const = 0;

    // Override to declare arguments, options and flags.
    virtual void setup(CommandDef &) {}

    // Execute the command. Return 0 for success, non-zero for error.
    virtual int handle() = 0;

    // ---------------------------------------------------------------------------
    // Output helpers — available inside handle().
    void line(std::string_view text) { *out_ << text << '\n'; }
    void info(std::string_view text) {
        *out_ << term::bg_green("  INFO  ") << ' ' << text << '\n';
    }
    void error(std::string_view text) {
        *err_ << term::bg_red("  ERROR ") << ' ' << text << '\n';
    }
    void warn(std::string_view text) {
        *out_ << term::bg_yellow("  WARN  ") << ' ' << text << '\n';
    }
    void success(std::string_view text) {
        *out_ << term::green("  ✓ ") << text << '\n';
    }
    void comment(std::string_view text) {
        *out_ << term::dim(text) << '\n';
    }
    void newline() { *out_ << '\n'; }

    // ---------------------------------------------------------------------------
    // Interactive input helpers.

    // Prompt the user and return their input; returns default_val on empty input.
    std::string ask(std::string_view question, std::string_view default_val = "") {
        *out_ << question;
        if (!default_val.empty())
            *out_ << " [" << default_val << "]";
        *out_ << ": ";
        out_->flush();
        std::string answer;
        if (!std::getline(*in_, answer) || answer.empty())
            return std::string(default_val);
        return answer;
    }

    // Ask a yes/no question; returns default_val when input is empty.
    bool confirm(std::string_view question, bool default_val = false) {
        *out_ << question << " (" << (default_val ? "Y/n" : "y/N") << "): ";
        out_->flush();
        std::string answer;
        if (!std::getline(*in_, answer) || answer.empty())
            return default_val;
        return std::tolower(static_cast<unsigned char>(answer[0])) == 'y';
    }

    // Present a numbered list and return the index of the chosen item.
    // On invalid input retries up to 3 times; falls back to default_index.
    int choice_index(std::string_view question, const std::vector<std::string> &choices,
                     int default_index = 0) {
        *out_ << question;
        if (default_index >= 0 && default_index < static_cast<int>(choices.size()))
            *out_ << " [" << choices[default_index] << "]";
        *out_ << ":\n";
        for (int i = 0; i < static_cast<int>(choices.size()); ++i)
            *out_ << "  " << i << ") " << choices[i] << '\n';
        for (int attempt = 0; attempt < 3; ++attempt) {
            *out_ << "> ";
            out_->flush();
            std::string answer;
            if (!std::getline(*in_, answer) || answer.empty())
                return default_index;
            // Numeric index
            bool all_dig = !answer.empty() &&
                           std::all_of(answer.begin(), answer.end(),
                                       [](unsigned char c) { return std::isdigit(c); });
            if (all_dig) {
                int idx = std::stoi(answer);
                if (idx >= 0 && idx < static_cast<int>(choices.size()))
                    return idx;
            }
            // String match
            for (int i = 0; i < static_cast<int>(choices.size()); ++i)
                if (choices[i] == answer)
                    return i;
            *out_ << "Invalid choice. Please enter 0-" << (choices.size() - 1) << ".\n";
        }
        return default_index;
    }

    // Present a numbered list and return the chosen string value.
    std::string choice(std::string_view question, const std::vector<std::string> &choices,
                       int default_index = 0) {
        return choices[choice_index(question, choices, default_index)];
    }

    // ---------------------------------------------------------------------------
    // Table output — ASCII bordered table with auto-sized columns.
    void table(const std::vector<std::string> &headers,
               const std::vector<std::vector<std::string>> &rows) {
        std::vector<size_t> widths(headers.size(), 0);
        for (size_t c = 0; c < headers.size(); ++c)
            widths[c] = headers[c].size();
        for (const auto &row : rows)
            for (size_t c = 0; c < row.size() && c < widths.size(); ++c)
                widths[c] = std::max(widths[c], row[c].size());

        auto sep = [&] {
            *out_ << '+';
            for (size_t w : widths)
                *out_ << std::string(w + 2, '-') << '+';
            *out_ << '\n';
        };
        auto print_row = [&](const std::vector<std::string> &cells) {
            *out_ << '|';
            for (size_t c = 0; c < widths.size(); ++c) {
                const std::string &cell = c < cells.size() ? cells[c] : "";
                *out_ << ' ' << std::left << std::setw(static_cast<int>(widths[c])) << cell
                      << " |";
            }
            *out_ << '\n';
        };
        sep();
        print_row(headers);
        sep();
        for (const auto &row : rows)
            print_row(row);
        sep();
    }

    // ---------------------------------------------------------------------------
    // Progress bar — returns a ProgressBar bound to this command's output stream.
    ProgressBar create_progress(size_t total) { return ProgressBar(total, *out_); }

    // ---------------------------------------------------------------------------
    // Internal: redirect streams (called by Application::run before handle()).
    void set_output(std::ostream &out, std::ostream &err) {
        out_ = &out;
        err_ = &err;
    }
    void set_input(std::istream &in) { in_ = &in; }

    virtual ~Command() = default;
};

} // namespace caramel::console
