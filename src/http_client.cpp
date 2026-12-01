// src/http_client.cpp — PendingRequest::send implementation using httplib.
#include <caramel/http_client.hpp>
#include <chrono>
#include <httplib.h>
#include <thread>

namespace caramel {

HttpResponse PendingRequest::send(const std::string &method, const std::string &url,
                                   std::string body) {
    // Build a record for fake matching / assertion.
    HttpRequestRecord rec{method, url, body, headers_, content_type_};

    // If fake is active, return the fake response (no real network call).
    if (auto fake_resp = detail::check_fake(rec))
        return *fake_resp;

    // Parse scheme + host[:port] + path from the URL.
    std::string host, path;
    int port = 80;
    {
        std::string_view s = url;
        if (s.starts_with("https://")) { s.remove_prefix(8); port = 443; }
        else if (s.starts_with("http://")) { s.remove_prefix(7); }
        else throw HttpClientError("Unsupported URL scheme: " + url);
        auto path_start = s.find('/');
        std::string_view authority =
            path_start == std::string_view::npos ? s : s.substr(0, path_start);
        path = path_start == std::string_view::npos ? "/" : std::string(s.substr(path_start));
        if (auto colon = authority.rfind(':'); colon != std::string_view::npos) {
            host = std::string(authority.substr(0, colon));
            auto port_sv = authority.substr(colon + 1);
            port = 0;
            for (char c : port_sv)
                port = port * 10 + (c - '0');
        } else {
            host = std::string(authority);
        }
    }

    httplib::Headers hl_headers;
    for (const auto &[k, v] : headers_)
        hl_headers.emplace(k, v);

    auto do_request = [&]() -> HttpResponse {
        httplib::Client cli(host, port);
        cli.set_connection_timeout(timeout_secs_, 0);
        cli.set_read_timeout(timeout_secs_, 0);
        cli.set_write_timeout(timeout_secs_, 0);
        cli.set_follow_location(true);

        httplib::Result result;
        const std::string ct = body.empty() ? "" : content_type_;
        if (method == "GET")
            result = cli.Get(path, hl_headers);
        else if (method == "HEAD")
            result = cli.Head(path, hl_headers);
        else if (method == "POST")
            result = cli.Post(path, hl_headers, body, ct);
        else if (method == "PUT")
            result = cli.Put(path, hl_headers, body, ct);
        else if (method == "PATCH")
            result = cli.Patch(path, hl_headers, body, ct);
        else if (method == "DELETE")
            result = cli.Delete(path, hl_headers);
        else
            throw HttpClientError("Unknown HTTP method: " + method);

        if (!result)
            throw HttpClientError("HTTP connection error (" +
                                  httplib::to_string(result.error()) + "): " + url);

        std::map<std::string, std::string, std::less<>> resp_headers;
        for (const auto &[k, v] : result->headers)
            resp_headers[k] = v;
        return HttpResponse{result->status, result->body, std::move(resp_headers)};
    };

    // Retry loop (retries on exception, not on HTTP error status).
    int attempts = 0;
    while (true) {
        try {
            return do_request();
        } catch (...) {
            if (attempts >= retry_times_)
                throw;
            ++attempts;
            if (retry_delay_ > 0)
                std::this_thread::sleep_for(std::chrono::seconds(retry_delay_));
        }
    }
}

} // namespace caramel
