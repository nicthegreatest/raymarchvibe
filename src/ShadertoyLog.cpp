#include "ShadertoyLog.h"

namespace {

std::string Redacted(const std::string& text, const std::string& secret) {
    return RedactSecret(text, secret);
}

} // namespace

std::string RedactSecret(const std::string& text, const std::string& secret) {
    if (secret.empty() || text.empty())
        return text;
    std::string redacted = text;
    const std::string replacement = "[redacted]";
    std::size_t found = redacted.find(secret);
    while (found != std::string::npos) {
        redacted.replace(found, secret.size(), replacement);
        found = redacted.find(secret, found + replacement.size());
    }
    return redacted;
}

std::string ShadertoyRequestPath(const std::string& shaderId, const std::string& apiKey) {
    return "/api/v1/shaders/" + shaderId + "?key=" + apiKey;
}

std::string ShadertoyLogPath(const std::string& shaderId) {
    return "/api/v1/shaders/" + shaderId;
}

std::string ShadertoyFetchLogLine(const std::string& shaderId) {
    return "ShadertoyIntegration: Fetching shader " + shaderId + " from https://www.shadertoy.com" + ShadertoyLogPath(shaderId);
}

std::string ShadertoySuccessMessage(const std::string& shaderId) {
    return "Successfully fetched code for " + shaderId;
}

std::string ShadertoyHttpError(const std::string& shaderId, int status, const std::string& body, const std::string& secret) {
    std::string message = "Error fetching Shadertoy " + shaderId + ": HTTP Status " + std::to_string(status);
    if (!body.empty())
        message += "\nResponse: " + body.substr(0, 300);
    return Redacted(message, secret);
}

std::string ShadertoyTransportError(const std::string& shaderId, const std::string& detail, const std::string& secret) {
    return Redacted("HTTP request failed for Shadertoy " + shaderId + ". Error: " + detail, secret);
}

std::string ShadertoyJsonError(const std::string& detail, const std::string& secret) {
    return Redacted("JSON parsing error for Shadertoy response: " + detail, secret);
}

std::string ShadertoyUnexpectedBody(const std::string& shaderId, const std::string& body, const std::string& secret) {
    std::string message = "Error: JSON structure from Shadertoy unexpected for ID: " + shaderId;
    if (!body.empty())
        message += ". Response (first 300 chars): " + body.substr(0, 300);
    return Redacted(message, secret);
}
