// include/caramel/http/upload.hpp
// Multipart file upload parsing — UploadedFile, MultipartParser
//
// Laravel equivalent: Illuminate\Http\UploadedFile, $request->file('avatar')
//
// Usage:
//   auto files = MultipartParser::parse(request.body, boundary);
//   if (files.count("avatar")) {
//       auto &f = files.at("avatar");
//       f.store("/tmp/" + f.original_name);
//   }
//
//   // Or via the Request helper:
//   auto parsed = UploadedRequest::from(request);
//   if (parsed.has_file("document")) {
//       auto &f = parsed.file("document");
//       f.store("/uploads/");
//   }
#pragma once
#include <caramel/http.hpp>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel::http {

// ---------------------------------------------------------------------------
// UploadedFile — a parsed file part from a multipart/form-data body
// ---------------------------------------------------------------------------
struct UploadedFile {
    std::string field_name;     // form field name (e.g. "avatar")
    std::string original_name;  // original filename from browser
    std::string content_type;   // MIME type
    std::string content;        // raw file bytes
    std::size_t size() const { return content.size(); }

    bool is_valid() const { return !content.empty() || !original_name.empty(); }

    // Get the file extension (without dot), e.g. "pdf"
    std::string extension() const {
        namespace fs = std::filesystem;
        return fs::path(original_name).extension().string().substr(1); // strip "."
    }

    // Store to a directory; returns the full path
    std::string store(const std::string &directory,
                      const std::string &name = "") const {
        namespace fs = std::filesystem;
        fs::create_directories(directory);
        const std::string filename = name.empty() ? original_name : name;
        const auto path = fs::path(directory) / filename;
        std::ofstream out(path, std::ios::binary);
        if (!out)
            throw std::runtime_error("UploadedFile: cannot write to " + path.string());
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        return path.string();
    }
};

// ---------------------------------------------------------------------------
// MultipartParser — parse multipart/form-data bodies
// ---------------------------------------------------------------------------
class MultipartParser {
public:
    using FilesMap  = std::unordered_map<std::string, UploadedFile>;
    using FieldsMap = std::unordered_map<std::string, std::string>;

    struct Result {
        FilesMap  files;
        FieldsMap fields; // non-file form fields
    };

    // Extract boundary from Content-Type header value
    // e.g. "multipart/form-data; boundary=----WebKitFormBoundary..."
    static std::optional<std::string> extract_boundary(const std::string &content_type) {
        const std::string marker = "boundary=";
        auto pos = content_type.find(marker);
        if (pos == std::string::npos) return std::nullopt;
        std::string boundary = content_type.substr(pos + marker.size());
        // Strip optional quotes
        if (!boundary.empty() && boundary.front() == '"') {
            boundary = boundary.substr(1, boundary.rfind('"') - 1);
        }
        // Strip trailing whitespace/semicolon
        while (!boundary.empty() && (boundary.back() == ';' || boundary.back() == ' '))
            boundary.pop_back();
        return boundary;
    }

    // Parse multipart/form-data body given an explicit boundary string
    static Result parse(const std::string &body, const std::string &boundary) {
        Result result;
        if (boundary.empty() || body.empty()) return result;

        const std::string delimiter = "--" + boundary;
        const std::string end_marker = "--" + boundary + "--";
        const std::string crlf = "\r\n";

        std::size_t pos = 0;

        // Find first boundary
        pos = body.find(delimiter, pos);
        if (pos == std::string::npos) return result;
        pos += delimiter.size();

        while (pos < body.size()) {
            // Skip CRLF after boundary
            if (body.substr(pos, 2) == crlf) pos += 2;
            else if (body.substr(pos, 2) == "--") break; // end marker suffix
            else break;

            // Find end of headers
            const std::string header_end = "\r\n\r\n";
            auto headers_end = body.find(header_end, pos);
            if (headers_end == std::string::npos) break;

            const std::string headers_block = body.substr(pos, headers_end - pos);
            pos = headers_end + 4; // skip \r\n\r\n

            // Parse this part's headers
            std::string disposition;
            std::string part_content_type;
            parse_part_headers(headers_block, disposition, part_content_type);

            // Find the end of this part (next boundary)
            auto next_boundary = body.find("\r\n" + delimiter, pos);
            if (next_boundary == std::string::npos) {
                next_boundary = body.find(delimiter, pos);
                if (next_boundary == std::string::npos) break;
                // No leading CRLF
            } else {
                // Content ends before the \r\n
                std::string part_content = body.substr(pos, next_boundary - pos);
                pos = next_boundary + 2 + delimiter.size(); // skip \r\n + delimiter

                // Check if next is end marker
                bool is_end = (pos < body.size() && body.substr(pos, 2) == "--");

                // Parse Content-Disposition
                std::string field_name  = extract_disposition_param(disposition, "name");
                std::string filename    = extract_disposition_param(disposition, "filename");

                if (!field_name.empty()) {
                    if (!filename.empty()) {
                        // File field
                        UploadedFile f;
                        f.field_name    = field_name;
                        f.original_name = filename;
                        f.content_type  = part_content_type.empty() ? "application/octet-stream" : part_content_type;
                        f.content       = std::move(part_content);
                        result.files[field_name] = std::move(f);
                    } else {
                        // Plain text field
                        result.fields[field_name] = std::move(part_content);
                    }
                }

                if (is_end) break;
                continue;
            }

            // Handle case without leading CRLF before boundary
            std::string part_content = body.substr(pos, next_boundary - pos);
            pos = next_boundary + delimiter.size();

            std::string field_name = extract_disposition_param(disposition, "name");
            std::string filename   = extract_disposition_param(disposition, "filename");

            if (!field_name.empty()) {
                if (!filename.empty()) {
                    UploadedFile f;
                    f.field_name    = field_name;
                    f.original_name = filename;
                    f.content_type  = part_content_type.empty() ? "application/octet-stream" : part_content_type;
                    f.content       = std::move(part_content);
                    result.files[field_name] = std::move(f);
                } else {
                    result.fields[field_name] = std::move(part_content);
                }
            }
            break;
        }
        return result;
    }

    // Parse from a Request directly (reads Content-Type for boundary)
    static Result parse(const Request &req) {
        const std::string ct = req.content_type();
        auto boundary_opt = extract_boundary(ct);
        if (!boundary_opt) return {};
        return parse(req.body, *boundary_opt);
    }

private:
    static void parse_part_headers(const std::string &block,
                                   std::string &disposition,
                                   std::string &content_type) {
        std::istringstream ss(block);
        std::string line;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (ci_starts_with(line, "content-disposition:")) {
                disposition = line.substr(20);
                while (!disposition.empty() && disposition.front() == ' ')
                    disposition.erase(0, 1);
            } else if (ci_starts_with(line, "content-type:")) {
                content_type = line.substr(13);
                while (!content_type.empty() && content_type.front() == ' ')
                    content_type.erase(0, 1);
            }
        }
    }

    static bool ci_starts_with(const std::string &s, const std::string &prefix) {
        if (s.size() < prefix.size()) return false;
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(s[i])) !=
                std::tolower(static_cast<unsigned char>(prefix[i])))
                return false;
        }
        return true;
    }

    // Extract a parameter from Content-Disposition like name="avatar"
    static std::string extract_disposition_param(const std::string &disp,
                                                 const std::string &param) {
        const std::string search = param + "=\"";
        auto pos = disp.find(search);
        if (pos == std::string::npos) return "";
        pos += search.size();
        auto end = disp.find('"', pos);
        if (end == std::string::npos) return "";
        return disp.substr(pos, end - pos);
    }
};

// ---------------------------------------------------------------------------
// UploadedRequest — Request wrapper with parsed files and fields
// ---------------------------------------------------------------------------
class UploadedRequest {
public:
    explicit UploadedRequest(const Request &req)
        : req_(req), result_(MultipartParser::parse(req)) {}

    static UploadedRequest from(const Request &req) { return UploadedRequest(req); }

    // ---- file access ----
    bool has_file(const std::string &name) const {
        return result_.files.count(name) > 0;
    }

    const UploadedFile &file(const std::string &name) const {
        auto it = result_.files.find(name);
        if (it == result_.files.end())
            throw std::out_of_range("UploadedRequest: no file field '" + name + "'");
        return it->second;
    }

    const MultipartParser::FilesMap &all_files() const { return result_.files; }

    // ---- field access ----
    bool has_field(const std::string &name) const {
        return result_.fields.count(name) > 0 ||
               req_.query.count(name) > 0;
    }

    std::string field(const std::string &name, const std::string &default_val = "") const {
        auto it = result_.fields.find(name);
        if (it != result_.fields.end()) return it->second;
        auto q = req_.query.find(name);
        if (q != req_.query.end()) return q->second;
        return default_val;
    }

    const MultipartParser::FieldsMap &all_fields() const { return result_.fields; }

    // ---- pass-through to underlying request ----
    const Request &request() const { return req_; }

private:
    const Request &req_;
    MultipartParser::Result result_;
};

} // namespace caramel::http

// Also include a convenient sstream for the parser
#include <sstream>
