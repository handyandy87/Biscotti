// What each app's screens show with the screensaver up, drawn on the Mac: a black 1280x720 TV frame and a
// black 854x480 GamePad frame per app, with the app's asset at the idle manager's first two places (a real
// IdleManager on a fake clock and a fixed seed) at the scene's alpha. Writes the frames and, in
// DIR/sheets, a labeled sheet per app, one of the GamePad's own dim and an index of those.
//
//   idle-render DIR [ROOT]    ROOT is the repo checkout, default ..
//
// make idle-render builds and runs it. Needs MacPorts' cairo.

#include "IdleCard.h"

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

using namespace Present;

namespace {

constexpr int kScreens[2][2] = { { 1280, 720 }, { 854, 480 } };
const char* const kScreenNames[2] = { "TV", "GamePad" };

struct Scenes {
    IdleScene first;
    IdleScene second;
};

// The scene at the screensaver's first place and again at its second, once each fade in is done.
Scenes runManager(float aspect, float widthShare)
{
    double now = 0;
    IdleManager::Hooks hooks;
    hooks.now = [&now] { return now; };
    IdleManager manager({ }, hooks, 1);
    manager.setAsset(aspect, widthShare);
    auto step = [&] {
        now += 1000.0 / 60;
        manager.tick();
    };
    int guard = 0;
    while (manager.state() != IdleState::Screensaver && ++guard < 200000)
        step();
    while (manager.scene().alpha < IdleManager::kBrightness && ++guard < 400000)
        step();
    Scenes scenes;
    scenes.first = manager.scene();
    guard = 0;
    auto moved = [&] {
        IdleScene scene = manager.scene();
        return (scene.place[0].x != scenes.first.place[0].x || scene.place[0].y != scenes.first.place[0].y) && scene.alpha >= IdleManager::kBrightness;
    };
    while (!moved() && ++guard < 400000)
        step();
    scenes.second = manager.scene();
    return scenes;
}

cairo_surface_t* blackFrame(int screen)
{
    cairo_surface_t* frame = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kScreens[screen][0], kScreens[screen][1]);
    cairo_t* cr = cairo_create(frame);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    return frame;
}

// The asset scaled into the place at the scene's alpha, over black.
cairo_surface_t* composeFrame(cairo_surface_t* asset, const IdleScene& scene, int screen)
{
    cairo_surface_t* frame = blackFrame(screen);
    cairo_t* cr = cairo_create(frame);
    const IdleRect& place = scene.place[screen];
    cairo_translate(cr, place.x, place.y);
    cairo_scale(cr, static_cast<double>(place.width) / cairo_image_surface_get_width(asset),
        static_cast<double>(place.height) / cairo_image_surface_get_height(asset));
    cairo_set_source_surface(cr, asset, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_paint_with_alpha(cr, scene.alpha);
    cairo_destroy(cr);
    return frame;
}

// A square gradient standing in for album art.
cairo_surface_t* standInArt()
{
    cairo_surface_t* art = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 640, 640);
    cairo_t* cr = cairo_create(art);
    cairo_pattern_t* gradient = cairo_pattern_create_linear(0, 0, 640, 640);
    cairo_pattern_add_color_stop_rgb(gradient, 0, 0.85, 0.25, 0.30);
    cairo_pattern_add_color_stop_rgb(gradient, 0.5, 0.95, 0.70, 0.25);
    cairo_pattern_add_color_stop_rgb(gradient, 1, 0.15, 0.30, 0.65);
    cairo_set_source(cr, gradient);
    cairo_paint(cr);
    cairo_pattern_destroy(gradient);
    cairo_destroy(cr);
    return art;
}

struct Panel {
    cairo_surface_t* image { nullptr };
    std::string label;
    // A dashed outline of this safe area, if any.
    bool guide { false };
};

constexpr double kCell = 760;
constexpr double kScale = kCell / 1280;
constexpr double kGap = 20;

std::vector<std::string> wrap(cairo_t* cr, const std::string& text, double width)
{
    std::vector<std::string> lines;
    std::string line;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(' ', at);
        if (end == std::string::npos)
            end = text.size();
        std::string word = text.substr(at, end - at);
        std::string tryLine = line.empty() ? word : line + " " + word;
        cairo_text_extents_t extents;
        cairo_text_extents(cr, tryLine.c_str(), &extents);
        if (extents.x_advance > width && !line.empty()) {
            lines.push_back(line);
            line = word;
        } else
            line = tryLine;
        at = end + 1;
    }
    if (!line.empty())
        lines.push_back(line);
    return lines;
}

void setText(cairo_t* cr, double size, bool bold)
{
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
}

double drawLines(cairo_t* cr, const std::vector<std::string>& lines, double x, double y, double lineHeight)
{
    for (auto& line : lines) {
        y += lineHeight;
        cairo_move_to(cr, x, y);
        cairo_show_text(cr, line.c_str());
    }
    return y;
}

// Panels two to a row in cells kCell wide, each under its label, at one scale so the screens stay in
// proportion. The header sits across the top.
cairo_surface_t* makeSheet(const std::string& title, const std::string& note, const std::vector<Panel>& panels)
{
    double width = 2 * kCell + 3 * kGap;
    cairo_surface_t* probe = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t* pr = cairo_create(probe);
    setText(pr, 14, false);
    std::vector<std::vector<std::string>> labels;
    for (auto& panel : panels)
        labels.push_back(wrap(pr, panel.label, kCell));
    auto noteLines = wrap(pr, note, width - 2 * kGap);
    cairo_destroy(pr);
    cairo_surface_destroy(probe);

    double headerHeight = kGap + 26 + noteLines.size() * 18 + kGap;
    std::vector<double> rowHeights;
    for (size_t i = 0; i < panels.size(); i += 2) {
        double most = 0;
        for (size_t k = i; k < std::min(panels.size(), i + 2); ++k) {
            double label = labels[k].size() * 18 + 6;
            double picture = cairo_image_surface_get_height(panels[k].image) * kScale;
            most = std::max(most, label + picture);
        }
        rowHeights.push_back(most + kGap);
    }
    double height = headerHeight;
    for (double row : rowHeights)
        height += row;

    cairo_surface_t* sheet = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(width), static_cast<int>(height));
    cairo_t* cr = cairo_create(sheet);
    cairo_set_source_rgb(cr, 0.17, 0.17, 0.19);
    cairo_paint(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    setText(cr, 20, true);
    cairo_move_to(cr, kGap, kGap + 20);
    cairo_show_text(cr, title.c_str());
    setText(cr, 14, false);
    cairo_set_source_rgb(cr, 0.8, 0.8, 0.82);
    drawLines(cr, noteLines, kGap, kGap + 26 - 4, 18);

    double y = headerHeight;
    for (size_t i = 0; i < panels.size(); ++i) {
        double x = kGap + (i % 2) * (kCell + kGap);
        const Panel& panel = panels[i];
        setText(cr, 14, false);
        cairo_set_source_rgb(cr, 0.9, 0.9, 0.92);
        double labelBottom = drawLines(cr, labels[i], x, y - 4, 18);
        double top = labelBottom + 8;
        double w = cairo_image_surface_get_width(panel.image) * kScale;
        double h = cairo_image_surface_get_height(panel.image) * kScale;
        cairo_save(cr);
        cairo_translate(cr, x, top);
        cairo_scale(cr, kScale, kScale);
        cairo_set_source_surface(cr, panel.image, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
        cairo_paint(cr);
        cairo_restore(cr);
        cairo_set_source_rgb(cr, 0.45, 0.45, 0.5);
        cairo_set_line_width(cr, 1);
        cairo_rectangle(cr, x - 0.5, top - 0.5, w + 1, h + 1);
        cairo_stroke(cr);
        if (panel.guide) {
            IdleRect safe = IdleManager::safeArea(cairo_image_surface_get_width(panel.image), cairo_image_surface_get_height(panel.image));
            double dashes[] = { 4, 4 };
            cairo_set_dash(cr, dashes, 2, 0);
            cairo_set_source_rgba(cr, 0.4, 0.8, 0.5, 0.8);
            cairo_rectangle(cr, x + safe.x * kScale, top + safe.y * kScale, safe.width * kScale, safe.height * kScale);
            cairo_stroke(cr);
            cairo_set_dash(cr, nullptr, 0, 0);
        }
        if (i % 2 == 1 || i + 1 == panels.size())
            y += rowHeights[i / 2];
    }
    cairo_destroy(cr);
    return sheet;
}

bool save(cairo_surface_t* surface, const std::string& path)
{
    if (cairo_surface_write_to_png(surface, path.c_str()) != CAIRO_STATUS_SUCCESS) {
        std::fprintf(stderr, "idle-render: couldn't write %s\n", path.c_str());
        return false;
    }
    std::printf("wrote %s\n", path.c_str());
    return true;
}

struct App {
    std::string name;
    std::string assetFile;
    float aspect;
    float widthShare;
};

std::string where(const IdleScene& scene, int screen)
{
    char text[64];
    snprintf(text, sizeof(text), "%d,%d %dx%d", scene.place[screen].x, scene.place[screen].y, scene.place[screen].width, scene.place[screen].height);
    return text;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: idle-render DIR [ROOT]\n");
        return 2;
    }
    std::string out = argv[1];
    std::string root = argc > 2 ? argv[2] : "..";
    std::string sheets = out + "/sheets";
    mkdir(out.c_str(), 0755);
    mkdir(sheets.c_str(), 0755);

    const std::string logoFile = "wiiu/SpotifyConnectU/assets/logo-on-white-or-dark.png";
    cairo_surface_t* logo = idleSurfaceFromPng((root + "/" + logoFile).c_str());
    if (!logo) {
        std::fprintf(stderr, "idle-render: no %s under %s\n", logoFile.c_str(), root.c_str());
        return 1;
    }

    const std::string source = "Mac render of present/idle-render.cpp";
    struct Sheet {
        std::string file;
        cairo_surface_t* image;
        std::string name;
    };
    std::vector<Sheet> madeSheets;
    int failures = 0;

    // The two image assets, LitefinU's lockup and Twitch's wordmark.
    App apps[] = {
        { "litefinu", "wiiu/LitefinU/assets/litefinu-lockup.png", 880 / 245.0f, 0.25f },
        { "twitch", "wiiu/TwitchU/branding/screensaver.png", 0, 0.25f },
    };
    for (auto& app : apps) {
        cairo_surface_t* asset = idleSurfaceFromPng((root + "/" + app.assetFile).c_str());
        if (!asset) {
            std::fprintf(stderr, "idle-render: no %s under %s\n", app.assetFile.c_str(), root.c_str());
            return 1;
        }
        float aspect = app.aspect > 0 ? app.aspect : static_cast<float>(cairo_image_surface_get_width(asset)) / cairo_image_surface_get_height(asset);
        Scenes scenes = runManager(aspect, app.widthShare);
        std::vector<Panel> panels;
        for (int screen = 0; screen < 2; ++screen) {
            for (int n = 0; n < 2; ++n) {
                const IdleScene& scene = n ? scenes.second : scenes.first;
                cairo_surface_t* frame = composeFrame(asset, scene, screen);
                failures += !save(frame, out + "/" + app.name + "-" + (screen ? "gamepad" : "tv") + "-" + std::to_string(n + 1) + ".png");
                panels.push_back({ frame, source + ", " + kScreenNames[screen] + ", place " + std::to_string(n + 1) + " (" + where(scene, screen) + " at alpha 0.7), from " + app.assetFile, true });
            }
        }
        // Rows are TV first then GamePad, two places each.
        char title[96];
        snprintf(title, sizeof(title), "%s screensaver", app.name == "litefinu" ? "LitefinU" : "TwitchU");
        cairo_surface_t* sheet = makeSheet(title, "Both screens black with the asset at the idle manager's first two places. The dashed green line is the safe area (5 percent in from each edge), drawn on the sheet only.", panels);
        madeSheets.push_back({ "sheet-" + app.name + ".png", sheet, title });
        for (auto& panel : panels)
            cairo_surface_destroy(panel.image);
        cairo_surface_destroy(asset);
    }

    // Spotify ConnectU's card.
    {
        Scenes scenes = runManager(kIdleCardAspect, kIdleCardShare);
        cairo_surface_t* art = standInArt();
        IdleCard playing { "Everything In Its Right Place (Remastered 2009)", "Radiohead, Thom Yorke and The Smile", "Kid A Mnesia Exhibition Deluxe Edition", "" };
        IdleCard accents { "Café del Mar", "Beyoncé – Ünïcödé Ärtïst Ñame Länger Than It Fits", "Short", "" };
        IdleCard longText { "A Very Long Title That Keeps Going Past The End Of Any Line The Card Could Give It And Then Some More Words After That", "An Artist Whose Name Is Also Far Too Long To Fit On One Line, With A Second Act And A Third", "An Album Title Just As Long As The Rest Of Them, Deluxe Anniversary Edition With Bonus Tracks", "" };
        IdleCard nothing;
        std::vector<Panel> panels;
        const std::string logoSource = ", logo from " + logoFile;
        for (int screen = 0; screen < 2; ++screen) {
            for (int n = 0; n < 2; ++n) {
                const IdleScene& scene = n ? scenes.second : scenes.first;
                const IdleRect& place = scene.place[screen];
                cairo_surface_t* card = drawIdleCard(playing, art, logo, place.width, place.height);
                cairo_surface_t* frame = composeFrame(card, scene, screen);
                failures += !save(frame, out + "/spotify-" + (screen ? "gamepad" : "tv") + "-" + std::to_string(n + 1) + ".png");
                panels.push_back({ frame, source + ", " + kScreenNames[screen] + ", place " + std::to_string(n + 1) + " (" + where(scene, screen) + " at alpha 0.7), drawIdleCard with a stand-in gradient for the art" + logoSource, true });
                cairo_surface_destroy(card);
            }
        }
        struct Variant {
            const char* name;
            const char* what;
            const IdleCard* card;
            cairo_surface_t* art;
        };
        Variant variants[] = {
            { "spotify-placeholder", "art missing, so the placeholder tile", &playing, nullptr },
            { "spotify-accents", "accented text that needs cutting, so the ellipsis lands on a code point", &accents, art },
            { "spotify-long", "long title, artist and album, wrapped to two lines each", &longText, art },
            { "spotify-nothing", "no track yet, so the placeholder and the text Nothing playing", &nothing, art },
        };
        for (auto& variant : variants) {
            for (int screen = 0; screen < 2; ++screen) {
                const IdleScene& scene = scenes.first;
                const IdleRect& place = scene.place[screen];
                cairo_surface_t* card = drawIdleCard(*variant.card, variant.art, logo, place.width, place.height);
                cairo_surface_t* frame = composeFrame(card, scene, screen);
                failures += !save(frame, out + "/" + variant.name + "-" + (screen ? "gamepad" : "tv") + ".png");
                panels.push_back({ frame, source + ", " + kScreenNames[screen] + ", place 1, " + variant.what, true });
                cairo_surface_destroy(card);
            }
        }
        cairo_surface_t* sheet = makeSheet("Spotify ConnectU screensaver card", "The card on both screens at the idle manager's first two places, then the variants: no art, accented text, no track. The dashed green line is the safe area, drawn on the sheet only.", panels);
        madeSheets.push_back({ "sheet-spotify.png", sheet, "Spotify ConnectU screensaver card" });
        for (auto& panel : panels)
            cairo_surface_destroy(panel.image);
        cairo_surface_destroy(art);
    }

    // The system's own dim of the GamePad, which the apps don't draw.
    {
        struct Boot {
            const char* app;
            const char* file;
        };
        Boot boots[] = { { "TwitchU", "wiiu/TwitchU/branding/boot-drc.png" }, { "LitefinU", "wiiu/LitefinU/branding/boot-drc.png" }, { "Spotify ConnectU", "wiiu/SpotifyConnectU/branding/boot-drc.png" } };
        std::vector<Panel> panels;
        for (auto& boot : boots) {
            cairo_surface_t* image = idleSurfaceFromPng((root + "/" + boot.file).c_str());
            if (!image) {
                std::fprintf(stderr, "idle-render: no %s under %s\n", boot.file, root.c_str());
                return 1;
            }
            int w = cairo_image_surface_get_width(image);
            int h = cairo_image_surface_get_height(image);
            for (int dim = 0; dim < 2; ++dim) {
                cairo_surface_t* panel = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
                cairo_t* cr = cairo_create(panel);
                cairo_set_source_surface(cr, image, 0, 0);
                cairo_paint(cr);
                if (dim) {
                    cairo_set_source_rgba(cr, 0, 0, 0, 0.7);
                    cairo_paint(cr);
                }
                cairo_destroy(cr);
                panels.push_back({ panel, std::string(dim ? "dimmed GamePad, simulation of the system's own dim (GamePad to about 30 percent), not drawn by the app: " : "GamePad at full brightness: ") + boot.app + ", from " + boot.file, false });
            }
            cairo_surface_destroy(image);
        }
        cairo_surface_t* sheet = makeSheet("Dimmed GamePad", "Simulation of the system's own dim (GamePad to about 30 percent), not drawn by the app. The app draws no dim; the system does it on its own timer and undoes it on its own inputs.", panels);
        madeSheets.push_back({ "sheet-dim.png", sheet, "Dimmed GamePad" });
        for (auto& panel : panels)
            cairo_surface_destroy(panel.image);
    }

    // The sheets side by side, two to a row.
    {
        double cell = 800;
        std::vector<double> heights;
        for (auto& made : madeSheets)
            heights.push_back(cairo_image_surface_get_height(made.image) * cell / cairo_image_surface_get_width(made.image));
        double row1 = std::max(heights[0], heights[1]) + 24;
        double row2 = std::max(heights[2], heights[3]) + 24;
        cairo_surface_t* index = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1600, static_cast<int>(row1 + row2));
        cairo_t* cr = cairo_create(index);
        cairo_set_source_rgb(cr, 0.08, 0.08, 0.09);
        cairo_paint(cr);
        for (size_t i = 0; i < madeSheets.size(); ++i) {
            cairo_save(cr);
            cairo_translate(cr, (i % 2) * cell, i < 2 ? 0 : row1);
            cairo_scale(cr, cell / cairo_image_surface_get_width(madeSheets[i].image), cell / cairo_image_surface_get_width(madeSheets[i].image));
            cairo_set_source_surface(cr, madeSheets[i].image, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
            cairo_paint(cr);
            cairo_restore(cr);
        }
        cairo_destroy(cr);
        failures += !save(index, sheets + "/INDEX.png");
        cairo_surface_destroy(index);
    }
    for (auto& made : madeSheets) {
        failures += !save(made.image, sheets + "/" + made.file);
        cairo_surface_destroy(made.image);
    }
    cairo_surface_destroy(logo);
    return failures ? 1 : 0;
}
