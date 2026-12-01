// tests/http_upload.cpp — unit tests for multipart file upload parsing
#include <caramel/http/upload.hpp>
#include <iostream>
#include <string>

using namespace caramel;
using namespace caramel::http;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Helpers to build multipart bodies
// ---------------------------------------------------------------------------
static std::string multipart_body(const std::string &boundary,
                                   const std::vector<std::tuple<std::string,std::string,std::string,std::string>> &parts) {
    // parts: {field_name, filename_or_empty, content_type_or_empty, content}
    std::string body;
    for (auto &[name, filename, ct, content] : parts) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"" + name + "\"";
        if (!filename.empty()) body += "; filename=\"" + filename + "\"";
        body += "\r\n";
        if (!ct.empty()) body += "Content-Type: " + ct + "\r\n";
        body += "\r\n";
        body += content;
        body += "\r\n";
    }
    body += "--" + boundary + "--\r\n";
    return body;
}

// ---------------------------------------------------------------------------

static void test_extract_boundary() {
    std::cout << "--- extract_boundary ---\n";
    auto b1 = MultipartParser::extract_boundary("multipart/form-data; boundary=----WebKitBoundary123");
    require(b1.has_value(),                              "boundary extracted");
    require(*b1 == "----WebKitBoundary123",              "correct boundary value");

    auto b2 = MultipartParser::extract_boundary("application/json");
    require(!b2.has_value(),                             "no boundary: nullopt");

    auto b3 = MultipartParser::extract_boundary("multipart/form-data; boundary=\"abc def\"");
    require(b3.has_value() && *b3 == "abc def",          "quoted boundary");
}

static void test_parse_single_text_field() {
    std::cout << "--- parse single text field ---\n";
    const std::string boundary = "TestBoundary123";
    std::string body = multipart_body(boundary, {
        {"username", "", "", "alice"}
    });

    auto result = MultipartParser::parse(body, boundary);
    require(result.fields.count("username") == 1, "username field parsed");
    require(result.fields.at("username") == "alice", "correct value");
    require(result.files.empty(),                  "no files");
}

static void test_parse_single_file() {
    std::cout << "--- parse single file ---\n";
    const std::string boundary = "BoundaryABC";
    std::string body = multipart_body(boundary, {
        {"avatar", "photo.jpg", "image/jpeg", "\xFF\xD8\xFF\xE0"}
    });

    auto result = MultipartParser::parse(body, boundary);
    require(result.files.count("avatar") == 1,             "avatar file parsed");
    auto &f = result.files.at("avatar");
    require(f.field_name == "avatar",                      "field_name correct");
    require(f.original_name == "photo.jpg",                "original filename");
    require(f.content_type  == "image/jpeg",               "content type");
    require(f.content == "\xFF\xD8\xFF\xE0",               "content bytes");
    require(f.size() == 4,                                 "size correct");
    require(f.extension() == "jpg",                        "extension");
    require(f.is_valid(),                                  "is_valid");
}

static void test_parse_multiple_parts() {
    std::cout << "--- parse multiple parts ---\n";
    const std::string boundary = "MultiPartBoundary";
    std::string body = multipart_body(boundary, {
        {"title",    "", "",           "My Document"},
        {"document", "report.pdf", "application/pdf", "%PDF-1.4 content"},
        {"tags",     "", "",           "news,tech"},
    });

    auto result = MultipartParser::parse(body, boundary);
    require(result.fields.count("title") == 1, "title field");
    require(result.fields.at("title") == "My Document", "title value");
    require(result.fields.count("tags") == 1,  "tags field");
    require(result.fields.at("tags") == "news,tech", "tags value");
    require(result.files.count("document") == 1, "document file");
    auto &f = result.files.at("document");
    require(f.original_name == "report.pdf",   "document filename");
    require(f.content_type  == "application/pdf", "document mime");
    require(f.content == "%PDF-1.4 content",   "document content");
}

static void test_parse_text_file() {
    std::cout << "--- parse text file ---\n";
    const std::string boundary = "BndText";
    std::string body = multipart_body(boundary, {
        {"notes", "notes.txt", "text/plain", "Hello\nWorld"}
    });

    auto result = MultipartParser::parse(body, boundary);
    require(result.files.count("notes") == 1,          "notes file");
    auto &f = result.files.at("notes");
    require(f.content == "Hello\nWorld",               "multiline content");
    require(f.extension() == "txt",                    "txt extension");
}

static void test_parse_empty_body() {
    std::cout << "--- parse empty body ---\n";
    auto result = MultipartParser::parse("", "boundary");
    require(result.files.empty(),   "empty body: no files");
    require(result.fields.empty(),  "empty body: no fields");
}

static void test_parse_from_request() {
    std::cout << "--- parse from Request ---\n";
    const std::string boundary = "ReqBoundary";
    std::string body = multipart_body(boundary, {
        {"file", "test.csv", "text/csv", "id,name\n1,Alice"}
    });

    Request req;
    req.method = "POST";
    req.path   = "/upload";
    req.body   = body;
    req.headers["content-type"] = "multipart/form-data; boundary=" + boundary;

    auto result = MultipartParser::parse(req);
    require(result.files.count("file") == 1,            "file from request");
    require(result.files.at("file").original_name == "test.csv", "correct filename");
}

static void test_uploaded_request() {
    std::cout << "--- UploadedRequest ---\n";
    const std::string boundary = "UploadBnd";
    std::string body = multipart_body(boundary, {
        {"description", "", "",             "My upload"},
        {"photo",       "pic.png", "image/png", "\x89PNG..."},
    });

    Request req;
    req.method = "POST";
    req.path   = "/upload";
    req.body   = body;
    req.headers["content-type"] = "multipart/form-data; boundary=" + boundary;

    auto ur = UploadedRequest::from(req);
    require(ur.has_file("photo"),                      "has_file: photo");
    require(!ur.has_file("missing"),                   "has_file: missing");
    require(ur.has_field("description"),               "has_field: description");

    auto &f = ur.file("photo");
    require(f.original_name == "pic.png",              "photo filename");
    require(f.content_type  == "image/png",            "photo mime");

    require(ur.field("description") == "My upload",   "field value");
    require(ur.field("missing", "default") == "default", "field default");
    require(ur.all_files().size() == 1,                "1 file total");
    require(ur.all_fields().size() == 1,               "1 field total");
}

static void test_uploaded_request_missing_file_throws() {
    std::cout << "--- UploadedRequest::file throws for missing ---\n";
    Request req;
    req.headers["content-type"] = "multipart/form-data; boundary=X";
    req.body = "--X--\r\n";

    auto ur = UploadedRequest::from(req);
    bool threw = false;
    try { ur.file("nonexistent"); }
    catch (const std::out_of_range &) { threw = true; }
    require(threw, "throws for missing file field");
}

static void test_uploaded_file_info() {
    std::cout << "--- UploadedFile info ---\n";
    UploadedFile f;
    f.field_name    = "doc";
    f.original_name = "report.pdf";
    f.content_type  = "application/pdf";
    f.content       = "PDF CONTENT";

    require(f.size() == 11,            "size");
    require(f.extension() == "pdf",    "extension");
    require(f.is_valid(),              "is_valid: has content");

    UploadedFile empty;
    require(!empty.is_valid(),         "is_valid: empty");
}

static void test_no_content_type_boundary() {
    std::cout << "--- No boundary in content-type ---\n";
    Request req;
    req.method = "POST";
    req.body   = "some body";
    req.headers["content-type"] = "application/json";

    auto result = MultipartParser::parse(req);
    require(result.files.empty(),   "no files for json request");
    require(result.fields.empty(),  "no fields for json request");
}

static void test_file_with_no_content_type() {
    std::cout << "--- File with no Content-Type in part ---\n";
    const std::string boundary = "NoCTBnd";
    // Build manually without Content-Type for the file part
    std::string body;
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"attach\"; filename=\"data.bin\"\r\n";
    body += "\r\n";
    body += "binary data";
    body += "\r\n";
    body += "--" + boundary + "--\r\n";

    auto result = MultipartParser::parse(body, boundary);
    require(result.files.count("attach") == 1,              "attach file parsed");
    require(result.files.at("attach").content_type == "application/octet-stream", "default mime");
    require(result.files.at("attach").content == "binary data", "correct content");
}

int main() {
    test_extract_boundary();
    test_parse_single_text_field();
    test_parse_single_file();
    test_parse_multiple_parts();
    test_parse_text_file();
    test_parse_empty_body();
    test_parse_from_request();
    test_uploaded_request();
    test_uploaded_request_missing_file_throws();
    test_uploaded_file_info();
    test_no_content_type_boundary();
    test_file_with_no_content_type();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
