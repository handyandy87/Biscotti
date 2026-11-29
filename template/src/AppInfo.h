// The app's version and its one-line description. The version is what a release is tagged with, and
// the release workflow stops when the two differ. Each macro appears once in src.
//
// The name comes from the Makefile's TARGET: it's the wuhb's name, and in lowercase the app's
// folder on the SD card, sd:/wiiu/<name>, and its log lines' prefix (APP_NAME and APP_FOLDER).
// APP_TITLE is the Makefile's TITLE, the name on the Menu and on the error page.

#pragma once

#define WEBAPP_VERSION(text) inline constexpr const char* kAppVersion = text
#define WEBAPP_DESCRIPTION(text) inline constexpr const char* kAppDescription = text

namespace App {

WEBAPP_VERSION("v0.1.0");
WEBAPP_DESCRIPTION("A web app for the Wii U on the Biscotti engine");

} // namespace App
