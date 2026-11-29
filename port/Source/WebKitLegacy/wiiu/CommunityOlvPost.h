/*
 * How the olv backend fills nn::olv::UploadPostDataByPostAppParam before it opens the post screen:
 * the order of the setters and what their answers mean. Plain C++ over function pointers, so the Mac
 * tests it with stand-ins for the library's setters.
 *
 * Every setter answers an nn::Result: 0x01100080 for success, the top bit set for a failure, and a
 * few copy paths answer plain 0, also a success. A setter that fails, or one the post needs that the
 * library doesn't export, stops the fill, and the screen never opens.
 *
 * Also how the backend reads the post screen's answer once it came back: the standard argument it
 * arrives under, the post id, and the results the library answers.
 */

#pragma once

#include "Community.h"
#include "CommunityFormat.h"

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace Biscotti {
namespace Community {

// The body text maximum the parameter starts with. SetBodyText rejects a longer text instead of
// cutting it, so SetBodyTextMaxLength has to come first. It takes 0 to 255.
constexpr uint32_t kOlvBodyDefaultMax = 100;
constexpr uint32_t kOlvBodyCeiling = 255;
// The topic tag and each search key, in UTF-16 units. The library has search key slots 0 to 4.
constexpr size_t kOlvTagMax = 50;
// The longest stamp TGA buildStampTga makes, a 200x200 one.
constexpr size_t kStampTgaMax = kTgaHeader + static_cast<size_t>(kStampLarge) * kStampLarge * 4;

inline bool olvSucceeded(uint32_t result)
{
    return !(result & 0x80000000u);
}

// The library's constructor, setters and launch. A null one isn't exported. construct and upload
// are always there, since the backend doesn't start without them.
struct OlvSetters {
    void (*construct)(void*) { nullptr };
    uint32_t (*setWork)(void*, uint8_t*, uint32_t) { nullptr };
    uint32_t (*setCommunity)(void*, uint32_t) { nullptr };
    uint32_t (*setBodyMax)(void*, uint32_t) { nullptr };
    uint32_t (*setBody)(void*, const uint16_t*) { nullptr };
    uint32_t (*setTopic)(void*, const uint16_t*) { nullptr };
    uint32_t (*setSearchKey)(void*, const uint16_t*, uint8_t) { nullptr };
    uint32_t (*setFlags)(void*, uint32_t) { nullptr };
    // Feeling is a 32-bit enum.
    uint32_t (*setFeeling)(void*, uint32_t) { nullptr };
    uint32_t (*setUrl)(void*, const char*) { nullptr };
    // App data, the pictures and the memo stay where they are: the setters keep the pointer, and
    // the launch copies the bytes.
    uint32_t (*setAppData)(void*, const uint8_t*, uint32_t) { nullptr };
    SetImage setImage { nullptr };
    SetImagePair setImagePair { nullptr };
    uint32_t (*setMemo)(void*, const uint8_t*, uint32_t) { nullptr };
    // One stamp's TGA. The library compresses and copies it during the call.
    uint32_t (*addStamp)(void*, const uint8_t*, uint32_t) { nullptr };
    int32_t (*upload)(const void*) { nullptr };
};

enum class OlvStep {
    None,
    Work,
    CommunityId,
    BodyMax,
    Body,
    Topic,
    SearchKey,
    Flags,
    Feeling,
    ExternalUrl,
    AppData,
    Image,
    Memo,
    Stamp,
};

// The setter's export name without its class, for the log.
inline const char* olvStepName(OlvStep step)
{
    switch (step) {
    case OlvStep::None:
        break;
    case OlvStep::Work:
        return "SetWork";
    case OlvStep::CommunityId:
        return "SetCommunityId";
    case OlvStep::BodyMax:
        return "SetBodyTextMaxLength";
    case OlvStep::Body:
        return "SetBodyText";
    case OlvStep::Topic:
        return "SetTopicTag";
    case OlvStep::SearchKey:
        return "SetSearchKey";
    case OlvStep::Flags:
        return "SetFlags";
    case OlvStep::Feeling:
        return "SetFeeling";
    case OlvStep::ExternalUrl:
        return "SetExternalUrl";
    case OlvStep::AppData:
        return "SetAppData";
    case OlvStep::Image:
        return "SetExternalImageData";
    case OlvStep::Memo:
        return "SetBodyMemo";
    case OlvStep::Stamp:
        return "AddStampData";
    }
    return "";
}

// What the page reads when a step stops the post: the field the step sets, or Unsupported for the
// work buffer and the extras. OlvFill::fields names an extra's field.
inline Refusal olvStepRefusal(OlvStep step)
{
    switch (step) {
    case OlvStep::None:
        return Refusal::None;
    case OlvStep::CommunityId:
        return Refusal::Community;
    case OlvStep::BodyMax:
    case OlvStep::Body:
        return Refusal::Text;
    case OlvStep::Topic:
        return Refusal::Topic;
    case OlvStep::SearchKey:
        return Refusal::SearchKey;
    case OlvStep::Flags:
        return Refusal::Spoiler;
    default:
        break;
    }
    return Refusal::Unsupported;
}

struct OlvFill {
    // None when every setter the post needs answered a success, and when canceled stopped the fill.
    OlvStep failed { OlvStep::None };
    // OlvPostFields::canceled answered true before a setter, which wasn't called.
    bool canceled { false };
    // The failing setter's answer. Unset when it isn't exported.
    uint32_t code { 0 };
    bool missing { false };
    // The extras the failed step sets, which the page reads as unsupported. 0 for a step whose
    // refusal olvStepRefusal names, and for the work buffer.
    uint32_t fields { 0 };
};

struct OlvPostFields {
    uint8_t* work { nullptr };
    uint32_t workBytes { 0 };
    uint32_t communityId { 0 };
    // The text maximum to install, at most kOlvBodyCeiling.
    uint32_t bodyMax { 0 };
    // UTF-16 units, each ending in a 0. Just the 0 is empty and its setter isn't called.
    const std::vector<uint16_t>* body { nullptr };
    const std::vector<uint16_t>* topic { nullptr };
    const std::vector<uint16_t>* searchKey { nullptr };
    // The searchKeys extra, each ending in a 0, into slots from 0. Taken over searchKey when it has
    // any.
    const std::vector<std::vector<uint16_t>>* searchKeys { nullptr };
    bool spoiler { false };
    // An explicit 0 is set too.
    bool feelingGiven { false };
    uint32_t feeling { 0 };
    // Null when not given.
    const char* url { nullptr };
    const uint8_t* appData { nullptr };
    uint32_t appDataBytes { 0 };
    // The checked picture and its thumbnail, if any. A thumbnail goes through the pair setter.
    const ScreenshotAttachments* image { nullptr };
    // The memo's TGA.
    const uint8_t* memo { nullptr };
    uint32_t memoBytes { 0 };
    // The stamps to offer, raw RGBA at their side. Null or empty adds none.
    const std::vector<Extras::Stamp>* stamps { nullptr };
    // Where each stamp's TGA is put for its call, kStampTgaMax bytes. Null uses a vector.
    uint8_t* stampScratch { nullptr };
    // Asked before every library call. True stops the post there, with nothing more called. Empty
    // never stops it.
    std::function<bool()> canceled;
    // Told before and after the constructor, every setter and UploadPostDataByPostApp, for the log.
    // `begin` true has no code yet; the constructor's end always has 0.
    std::function<void(const char* step, bool begin, uint32_t code)> trace;
};

// The extras a post asks for whose setter the library doesn't export. A thumbnail needs the pair
// setter and then not the single one.
inline uint32_t olvMissingFields(const OlvSetters& setters, const Extras& extras)
{
    uint32_t missing = 0;
    auto need = [&](Field field, bool exported) {
        if (extras.has(field) && !exported)
            missing |= fieldBit(field);
    };
    need(Field::AppData, setters.setAppData);
    need(Field::ExternalUrl, setters.setUrl);
    if (extras.has(Field::Thumbnail))
        need(Field::Thumbnail, setters.setImagePair);
    else
        need(Field::ExternalImage, setters.setImage);
    need(Field::BodyMemo, setters.setMemo);
    need(Field::Stamps, setters.addStamp);
    need(Field::Feeling, setters.setFeeling);
    need(Field::SearchKeys, setters.setSearchKey);
    return missing;
}

// Runs the setters on a constructed parameter in the order the library needs and stops at the first
// one that fails or is missing. The body maximum has to come before the body and SetWork before any
// stamp; the rest of the order is the SDK's own.
inline OlvFill fillOlvPost(void* param, const OlvSetters& setters, const OlvPostFields& fields)
{
    OlvFill fill;
    auto halted = [&] { return fill.failed != OlvStep::None || fill.canceled; };
    auto stop = [&](OlvStep which, uint32_t extras) {
        fill.failed = which;
        fill.fields = extras;
    };
    auto step = [&](OlvStep which, uint32_t extras, bool exported, auto call) {
        if (halted())
            return;
        if (!exported) {
            stop(which, extras);
            fill.missing = true;
            return;
        }
        if (fields.canceled && fields.canceled()) {
            fill.canceled = true;
            return;
        }
        if (fields.trace)
            fields.trace(olvStepName(which), true, 0);
        uint32_t code = call();
        if (fields.trace)
            fields.trace(olvStepName(which), false, code);
        if (!olvSucceeded(code)) {
            stop(which, extras);
            fill.code = code;
        }
    };
    auto given = [](const std::vector<uint16_t>* units) { return units && units->size() > 1; };

    step(OlvStep::Work, 0, setters.setWork, [&] { return setters.setWork(param, fields.work, fields.workBytes); });
    step(OlvStep::CommunityId, 0, setters.setCommunity, [&] { return setters.setCommunity(param, fields.communityId); });
    if (given(fields.body)) {
        // Without the export the library's own maximum stands, which still takes a short text.
        size_t units = fields.body->size() - 1;
        if (setters.setBodyMax || units > kOlvBodyDefaultMax)
            step(OlvStep::BodyMax, 0, setters.setBodyMax, [&] { return setters.setBodyMax(param, fields.bodyMax); });
        step(OlvStep::Body, 0, setters.setBody, [&] { return setters.setBody(param, fields.body->data()); });
    }
    if (given(fields.topic))
        step(OlvStep::Topic, 0, setters.setTopic, [&] { return setters.setTopic(param, fields.topic->data()); });
    if (fields.searchKeys && !fields.searchKeys->empty()) {
        constexpr uint32_t keys = fieldBit(Field::SearchKeys);
        if (fields.searchKeys->size() > kSearchKeySlots && !halted())
            stop(OlvStep::SearchKey, keys);
        for (size_t slot = 0; slot < fields.searchKeys->size(); ++slot) {
            const uint16_t* key = (*fields.searchKeys)[slot].data();
            step(OlvStep::SearchKey, keys, setters.setSearchKey, [&] { return setters.setSearchKey(param, key, static_cast<uint8_t>(slot)); });
        }
    } else if (given(fields.searchKey))
        step(OlvStep::SearchKey, 0, setters.setSearchKey, [&] { return setters.setSearchKey(param, fields.searchKey->data(), 0); });
    // The upload parameter's spoiler flag is bit 0.
    if (fields.spoiler)
        step(OlvStep::Flags, 0, setters.setFlags, [&] { return setters.setFlags(param, 1); });
    if (fields.feelingGiven)
        step(OlvStep::Feeling, fieldBit(Field::Feeling), setters.setFeeling, [&] { return setters.setFeeling(param, fields.feeling); });
    if (fields.url)
        step(OlvStep::ExternalUrl, fieldBit(Field::ExternalUrl), setters.setUrl, [&] { return setters.setUrl(param, fields.url); });
    if (fields.appData)
        step(OlvStep::AppData, fieldBit(Field::AppData), setters.setAppData, [&] { return setters.setAppData(param, fields.appData, fields.appDataBytes); });
    if (fields.image) {
        // A failing pair names both fields, a missing pair setter just the thumbnail.
        bool pair = fields.image->thumbnail;
        uint32_t extras = fieldBit(Field::ExternalImage) | (pair ? fieldBit(Field::Thumbnail) : 0);
        step(OlvStep::Image, extras, pair ? setters.setImagePair != nullptr : setters.setImage != nullptr,
            [&] { return setScreenshot(param, *fields.image, setters.setImage, setters.setImagePair).code; });
        if (fill.failed == OlvStep::Image && fill.missing && pair)
            fill.fields = fieldBit(Field::Thumbnail);
    }
    if (fields.memo)
        step(OlvStep::Memo, fieldBit(Field::BodyMemo), setters.setMemo, [&] { return setters.setMemo(param, fields.memo, fields.memoBytes); });
    // One scratch holds each stamp's TGA in turn, so the most that is wrapped at once is one stamp.
    // A stamp that won't wrap, or a list past kStampMax, stops the fill with code 0.
    if (fields.stamps && !fields.stamps->empty() && !halted()) {
        constexpr uint32_t stampField = fieldBit(Field::Stamps);
        std::vector<uint8_t> scratch;
        scratch.reserve(kStampTgaMax);
        if (fields.stamps->size() > kStampMax)
            stop(OlvStep::Stamp, stampField);
        for (size_t i = 0; i < fields.stamps->size() && !halted(); ++i) {
            const Extras::Stamp& stamp = (*fields.stamps)[i];
            if (!buildStampTga(stamp.side, stamp.rgba.data(), stamp.rgba.size(), scratch) || scratch.size() > kStampTgaMax) {
                stop(OlvStep::Stamp, stampField);
                break;
            }
            const uint8_t* tga = scratch.data();
            if (fields.stampScratch) {
                memcpy(fields.stampScratch, scratch.data(), scratch.size());
                tga = fields.stampScratch;
            }
            step(OlvStep::Stamp, stampField, setters.addStamp, [&] { return setters.addStamp(param, tga, static_cast<uint32_t>(scratch.size())); });
        }
    }
    return fill;
}

struct OlvLaunch {
    OlvFill fill;
    // Whether UploadPostDataByPostApp was called, and its answer.
    bool launched { false };
    uint32_t code { 0 };
    // fields.canceled stopped it before the constructor, a setter or the launch.
    bool canceled { false };
};

// Constructs the parameter, fills it and opens the post screen only when every setter succeeded and
// fields.canceled didn't answer true. `param` is zeroed memory, fresh for every post: the single
// picture setter leaves an earlier thumbnail in place. Every pointer in `fields` has to stay valid
// until this returns.
inline OlvLaunch launchOlvPost(void* param, const OlvSetters& setters, const OlvPostFields& fields)
{
    OlvLaunch launch;
    auto canceled = [&] { return fields.canceled && fields.canceled(); };
    if (canceled()) {
        launch.canceled = true;
        return launch;
    }
    auto trace = [&](const char* step, bool begin, uint32_t code) {
        if (fields.trace)
            fields.trace(step, begin, code);
    };
    trace("Construct", true, 0);
    setters.construct(param);
    trace("Construct", false, 0);
    launch.fill = fillOlvPost(param, setters, fields);
    launch.canceled = launch.fill.canceled || (launch.fill.failed == OlvStep::None && canceled());
    if (launch.fill.failed != OlvStep::None || launch.canceled)
        return launch;
    launch.launched = true;
    trace("UploadPostDataByPostApp", true, 0);
    launch.code = static_cast<uint32_t>(setters.upload(param));
    trace("UploadPostDataByPostApp", false, launch.code);
    return launch;
}

// What GetResultByPostApp answers once the post screen came back, besides 0 for a post. A cancel and
// almost every failure share kOlvCancelOrFailure. kOlvDetourOrPending is the screen closing after its
// browser detour, and also the result before anything came back. kOlvUndecodable is an answer in the
// arguments that didn't decode.
constexpr uint32_t kOlvCancelOrFailure = 0xA1109680u;
constexpr uint32_t kOlvDetourOrPending = 0xE1106380u;
constexpr uint32_t kOlvUndecodable = 0xA111F480u;

// For the log.
inline const char* olvReturnName(uint32_t result)
{
    switch (result) {
    case 0:
        return "success";
    case kOlvCancelOrFailure:
        return "cancel or failure";
    case kOlvDetourOrPending:
        return "browser detour, or nothing came back";
    case kOlvUndecodable:
        return "the answer didn't decode";
    }
    return "unknown";
}

// The standard argument the post screen's answer comes back under. The launch writes its name as 20
// bytes with the 0.
constexpr char kOlvReturnAnchor[] = "olv_miiverse_anchor";

// Whether SYSGetStandardArgs's name is `anchor`, with or without its 0 counted.
inline bool olvAnchorNamed(const void* name, uint32_t nameBytes, const char* anchor)
{
    auto letters = static_cast<uint32_t>(strlen(anchor));
    if (!name || (nameBytes != letters && nameBytes != letters + 1) || memcmp(name, anchor, letters))
        return false;
    return nameBytes == letters || !static_cast<const char*>(name)[letters];
}

// SYSGetStandardArgs's name and data: the answer is there when the name is the anchor and there is
// data.
inline bool olvReturnEnvelope(const void* name, uint32_t nameBytes, const void* data, uint32_t dataBytes)
{
    return olvAnchorNamed(name, nameBytes, kOlvReturnAnchor) && data && dataBytes;
}

// The post id field the library's objects keep, in bytes with the 0.
constexpr size_t kOlvPostIdBytes = 32;

// UploadedPostData::GetPostId's answer, read no further than kOlvPostIdBytes. Empty unless it ends
// inside that and every byte is printable ASCII.
inline std::string olvPostId(const char* id)
{
    if (!id)
        return { };
    size_t length = 0;
    while (length < kOlvPostIdBytes && id[length]) {
        if (id[length] < 0x21 || id[length] > 0x7e)
            return { };
        ++length;
    }
    if (length == kOlvPostIdBytes)
        return { };
    return std::string(id, length);
}

} // namespace Community
} // namespace Biscotti
