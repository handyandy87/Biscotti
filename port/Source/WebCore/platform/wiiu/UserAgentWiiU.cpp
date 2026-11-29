// The default user agent, macOS Safari's, which sites recognize. Safari sends 10_15_7 on every
// macOS. The version is Safari 26's, whose WebKit is the closest to this tree's, so a site that
// picks its code by version sends code the engine runs. The embedding can set its own per page.

#include "config.h"
#include "UserAgent.h"

#include <wtf/text/MakeString.h>

namespace WebCore {

String standardUserAgent(const String& applicationName, const String& applicationVersion)
{
    auto version = applicationName.isEmpty() ? emptyString() : applicationVersion;
    return makeString("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
        "(KHTML, like Gecko) Version/26.6.1 Safari/605.1.15"_s,
        applicationName.isEmpty() ? ""_s : " "_s, applicationName, version.isEmpty() ? ""_s : "/"_s, version);
}

} // namespace WebCore
