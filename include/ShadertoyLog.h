#pragma once

#include <string>

// The real request still carries the key. Nothing that is printed, stored on an error, or shown
// in the console is allowed to. `secret` is replaced wherever it appears. An empty secret is left
// alone so we do not blank an unrelated string.
std::string RedactSecret(const std::string& text, const std::string& secret);

std::string ShadertoyRequestPath(const std::string& shaderId, const std::string& apiKey);
std::string ShadertoyLogPath(const std::string& shaderId);
std::string ShadertoyFetchLogLine(const std::string& shaderId);
std::string ShadertoySuccessMessage(const std::string& shaderId);
std::string ShadertoyHttpError(const std::string& shaderId, int status, const std::string& body, const std::string& secret);
std::string ShadertoyTransportError(const std::string& shaderId, const std::string& detail, const std::string& secret);
std::string ShadertoyJsonError(const std::string& detail, const std::string& secret);
std::string ShadertoyUnexpectedBody(const std::string& shaderId, const std::string& body, const std::string& secret);
