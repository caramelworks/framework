#pragma once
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
// Command — base class for all application console commands.
// ---------------------------------------------------------------------------
class Command {
    std::ostream *out_ = &std::cout;
    std::ostream *err_ = &std::cerr;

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
    void info(std::string_view text) { *out_ << "INFO  " << text << '\n'; }
    void error(std::string_view text) { *err_ << "ERROR " << text << '\n'; }
    void warn(std::string_view text) { *out_ << "WARN  " << text << '\n'; }
    void newline() { *out_ << '\n'; }

    // ---------------------------------------------------------------------------
    // Internal: redirect output (called by Application::run before handle()).
    void set_output(std::ostream &out, std::ostream &err) {
        out_ = &out;
        err_ = &err;
    }

    virtual ~Command() = default;
};

} // namespace caramel::console
