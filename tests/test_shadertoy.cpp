#include "check.h"

#include "ShadertoyLog.h"

#include <string>

namespace {

bool ContainsSentinel(const std::string& text, const std::string& sentinel) {
    return text.find(sentinel) != std::string::npos;
}

void MessagesOmitTheSentinel(const std::string& text, const std::string& sentinel, const std::string& attribution) {
    CHECK(!ContainsSentinel(text, sentinel));
    CHECK(text.find(attribution) != std::string::npos);
}

} // namespace

void TestShadertoy() {
    const std::string sentinel = "dummy-sentinel-key-9f3a";
    const std::string shaderId = "Ab12Cd";
    const std::string credentialUrl = "https://www.shadertoy.com/api/v1/shaders/" + shaderId + "?key=" + sentinel;

    const std::string request = ShadertoyRequestPath(shaderId, sentinel);
    CHECK(ContainsSentinel(request, sentinel));

    MessagesOmitTheSentinel(ShadertoyFetchLogLine(shaderId), sentinel, shaderId);
    MessagesOmitTheSentinel(ShadertoySuccessMessage(shaderId), sentinel, shaderId);
    MessagesOmitTheSentinel(ShadertoyHttpError(shaderId, 403, credentialUrl, sentinel), sentinel, shaderId);
    CHECK(ShadertoyHttpError(shaderId, 403, credentialUrl, sentinel).find("403") != std::string::npos);
    MessagesOmitTheSentinel(ShadertoyTransportError(shaderId, "timeout " + credentialUrl, sentinel), sentinel, shaderId);
    CHECK(ShadertoyTransportError(shaderId, "timeout " + credentialUrl, sentinel).find("timeout") != std::string::npos);

    const std::string jsonError = ShadertoyJsonError("parse error near " + credentialUrl, sentinel);
    CHECK(!ContainsSentinel(jsonError, sentinel));
    CHECK(jsonError.find(shaderId) == std::string::npos || jsonError.find("JSON") != std::string::npos);
    CHECK(jsonError.find("JSON") != std::string::npos);

    MessagesOmitTheSentinel(ShadertoyUnexpectedBody(shaderId, credentialUrl, sentinel), sentinel, shaderId);

    const std::string redacted = RedactSecret(credentialUrl, sentinel);
    CHECK(!ContainsSentinel(redacted, sentinel));
    CHECK(redacted.find("[redacted]") != std::string::npos);
    CHECK(redacted.find(shaderId) != std::string::npos);

    const std::string untouched = RedactSecret("status 200 " + shaderId, "");
    CHECK(untouched.find(shaderId) != std::string::npos);
    CHECK(untouched.find("[redacted]") == std::string::npos);
}
