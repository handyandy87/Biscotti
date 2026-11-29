// TypeScript declarations for window.wiiu at 1.27.0. Every member is optional: a page gets only
// what its app turned on, so check has("name") before use. check-wiiu-dts.py compares this file
// with BridgeVersion.h, BridgeCapabilities.h, AppBridge.h, the UI sound table and the rumble
// patterns. window-wiiu.md and ../web.md describe every member.

interface WiiUVersion {
    readonly major: number;
    readonly minor: number;
    readonly patch: number;
    toString(): string;
}

interface WiiUPlayerCapability {
    readonly live: boolean;
    readonly vod: boolean;
    readonly seek: boolean;
    readonly quality: boolean;
    readonly ads: boolean;
    readonly captions: boolean;
}

interface WiiUGamepadCapability {
    readonly touch: boolean;
    readonly buttons: boolean;
    readonly sticks: boolean;
    readonly events: boolean;
}

interface WiiUStorageCapability {
    readonly cookies: boolean;
    readonly localStorage: boolean;
    readonly indexedDB: boolean;
    readonly persistent: boolean;
}

interface WiiUPlaybackRateCapability {
    readonly min: number;
    readonly max: number;
}

interface WiiUDiscoveryCapability {
    readonly version: number;
    readonly protocols: readonly ("udp" | "udp-json")[];
    readonly ports: readonly number[];
}

interface WiiUSoundCapability {
    readonly version: number;
    readonly names: readonly WiiUSoundName[];
}

interface WiiUInputCapability {
    readonly version: number;
    readonly rumble: boolean;
    readonly speaker: boolean;
    readonly patterns: readonly WiiURumblePattern[];
}

interface WiiUVersionedCapability {
    readonly version: number;
}

interface WiiUCookiesCapability {
    readonly version: number;
    readonly sealed: boolean;
}

interface WiiUAppCapability {
    readonly version: number;
    readonly exit: boolean;
    readonly address: boolean;
    readonly keys: boolean;
}

interface WiiUCapabilities {
    readonly player: false | WiiUPlayerCapability;
    readonly keyboard: boolean;
    readonly gamepad: false | WiiUGamepadCapability;
    readonly storage: false | WiiUStorageCapability;
    readonly mappedHosts: readonly string[];
    readonly video: boolean;
    readonly playbackRate: false | WiiUPlaybackRateCapability;
    readonly mediaSource: boolean;
    readonly matroska: boolean;
    readonly webAudio: boolean;
    readonly compositing: boolean;
    readonly exit: boolean;
    readonly discovery: false | WiiUDiscoveryCapability;
    readonly connect: false | WiiUVersionedCapability;
    readonly sound: false | WiiUSoundCapability;
    readonly input: false | WiiUInputCapability;
    readonly idle: false | WiiUVersionedCapability;
    readonly app: false | WiiUAppCapability;
    readonly chat: false | WiiUVersionedCapability;
    readonly videoplayer: false | WiiUVersionedCapability;
    readonly cookies: false | WiiUCookiesCapability;
    readonly wake: false | WiiUVersionedCapability;
    readonly trailer: false | WiiUVersionedCapability;
    readonly community: false | WiiUVersionedCapability;
}

// Names for has(): a capability, or a dotted name inside one, like "player.live".
type WiiUCapabilityName = string;

interface WiiUAppKeys {
    readonly MediaPlayPause: 415;
    readonly MediaRewind: 412;
    readonly MediaFastForward: 417;
    readonly ColorF0Red: 403;
    readonly ColorF1Green: 404;
    readonly ColorF2Yellow: 405;
    readonly ColorF3Blue: 406;
    readonly Info: 457;
    readonly ChannelUp: 427;
    readonly ChannelDown: 428;
}

interface WiiUApp {
    readonly version: 1;
    readonly state: "running" | "suspended";
    onsuspend: ((this: WiiUApp) => void) | null;
    onresume: ((this: WiiUApp) => void) | null;
    // Only there when the app takes it: check has("app.exit").
    readonly exit?: () => void;
    // The console's IPv4 address, "" with no link.
    readonly address: string;
    readonly keys: WiiUAppKeys;
}

interface WiiUCookies {
    readonly version: 1;
    // Whether the app's cookie jar is sealed.
    readonly sealed: boolean;
    // Deletes the host's cookies, HttpOnly ones too, its local storage and its cache entries. Returns
    // how many cookies went, -1 for a host that isn't a plain name.
    readonly clearHost: (host: string) => number;
    // False while WEBKIT_CURL_VERBOSE logs every request.
    readonly signInAllowed: () => boolean;
}

interface WiiUWakeNetwork {
    // The console's address, mask and broadcast address as dotted quads.
    readonly address: string;
    readonly netmask: string;
    readonly broadcast: string;
}

// What wiiu.wake.send() takes. packet is a magic packet as 204 hex digits. address is the subnet's
// broadcast address or "255.255.255.255", port is 7 or 9.
interface WiiUWakeSend {
    address: string;
    port: 7 | 9;
    packet: string;
}

interface WiiUWakeResult {
    readonly ok: boolean;
    // "" when it went, else "packet", "port", "address", "rate" (10 a minute), "network" or "socket".
    readonly reason: string;
}

interface WiiUWake {
    readonly version: 1;
    // The console's own network, or null while it isn't connected.
    readonly network: () => WiiUWakeNetwork | null;
    readonly send: (o: WiiUWakeSend) => WiiUWakeResult;
}

// The unproven extras' flags. A field with no console proof is refused as "unproven" unless its flag
// here is true.
interface WiiUCommunityUnproven {
    appData?: boolean;
    externalUrl?: boolean;
    externalImage?: boolean;
    postId?: boolean;
    thumbnail?: boolean;
    bodyMemo?: boolean;
    stamps?: boolean;
    feeling?: boolean;
    searchKeys?: boolean;
}

// What wiiu.community.open() takes. communityId is 1 to 4294967294, the app's Config's community when
// left out. postId is letters, digits, - and _, up to 22, and unproven.
interface WiiUCommunityOpen {
    communityId?: number;
    postId?: string;
    unproven?: WiiUCommunityUnproven;
}

// Top-down RGBA pixels. A view's own offset and length are used.
type WiiUCommunityPixels = Uint8Array | Uint8ClampedArray | ArrayBuffer;

// A stamp for the Post App's palette: side 100 or 200 and exactly side * side * 4 bytes.
interface WiiUCommunityStamp {
    side: 100 | 200;
    rgba: WiiUCommunityPixels;
}

// What wiiu.community.post() takes. text is up to 200 UTF-16 units, topic and searchKey up to 50. Each
// has to be well-formed text. spoiler is true only for the boolean true. The extras: appData up
// to 1024 bytes, externalUrl printable ASCII up to 255, externalImage a JPEG
// up to 512 KiB at 800x450, 400x240 or 320x240 or an 800x450 PNG up to 2 MiB, as bytes or a "data:image/png;base64," URL, that
// the engine turns into a JPEG. All but communityId are unproven. externalBinary and postId are refused as "field" on a post, as
// is any other name. thumbnail is a JPEG up to 128 KiB (171x96, 171x103 or 171x128 for the three sizes, 512 KiB with the picture) that goes with externalImage and is refused as "thumbnail" without it. bodyMemo is exactly
// 320x120x4 RGBA bytes and is refused with nonempty text. stamps is 1 to 100 stamps, 256 KiB of pixels in all. feeling is an
// integer from 0 to 5. searchKeys is 1 to 5 strings of 1 to 50 UTF-16 units and is refused with a nonempty searchKey.
interface WiiUCommunityPost {
    text: string;
    topic?: string;
    searchKey?: string;
    spoiler?: boolean;
    communityId?: number;
    appData?: Uint8Array | ArrayBuffer;
    externalUrl?: string;
    externalImage?: Uint8Array | ArrayBuffer | string;
    thumbnail?: Uint8Array | Uint8ClampedArray | ArrayBuffer;
    bodyMemo?: WiiUCommunityPixels;
    stamps?: readonly WiiUCommunityStamp[];
    feeling?: 0 | 1 | 2 | 3 | 4 | 5;
    searchKeys?: readonly string[];
    unproven?: WiiUCommunityUnproven;
}

type WiiUCommunityField = "communityId" | "appData" | "externalUrl" | "externalImage" | "externalBinary" | "postId"
    | "thumbnail" | "bodyMemo" | "stamps" | "feeling" | "searchKeys";

// What the Promise from wiiu.community.post() and open() resolves with. It never rejects. result is
// "posted" (post) or "opened" (open), "cancelled", "refused" or "failed". reason is "" for posted,
// opened and cancelled; for refused it is "text", "topic", "searchKey", "busy", "gap", "revival",
// "community", "spoiler", "field", "unproven" or "unsupported"; for failed it is "library", "init",
// "screen" or "thread". A post screen that came back without a result of 0 and a post id is failed
// with "screen", and cancelled is a call the app's exit or a HOME release stopped before the post
// screen or the portal was asked to open. retryMs is the wait left
// on a "gap", 0 otherwise. field names the extra a
// "field", "unproven" or "unsupported" refusal is about, "" otherwise. passed lists the extras the
// library was handed and unsupported the ones it refused.
interface WiiUCommunityResult {
    readonly ok: boolean;
    readonly result: "posted" | "opened" | "cancelled" | "refused" | "failed";
    readonly reason: string;
    readonly retryMs: number;
    readonly field: string;
    readonly passed: readonly WiiUCommunityField[];
    readonly unsupported: readonly WiiUCommunityField[];
}

interface WiiUCommunity {
    readonly version: 4;
    // Which Miiverse the console points at, "" until the engine has found out and when there is none.
    readonly revival: "" | "roseverse" | "juxt" | "protaverse";
    // The app's name for its community there, "" with no revival.
    readonly name: string;
    // True from a post or open the engine took until its screen has the foreground, the call is
    // answered or 20 s pass. Each change also goes to window as "wiiucommunitypending". Since version 4.
    readonly pending: boolean;
    readonly post: (o: WiiUCommunityPost) => Promise<WiiUCommunityResult>;
    readonly open: (o?: WiiUCommunityOpen) => Promise<WiiUCommunityResult>;
}

// What wiiu.chat.update() takes; the app gets these nine, trimmed, and nothing else.
interface WiiUChatInfo {
    channel: string;
    login: string;
    game: string;
    // The stream's title, up to 140 characters. Since version 5.
    title?: string;
    tags: string[];
    viewers: number;
    // Whole seconds the stream had been live, up to 8640000, else -1. Since version 5.
    uptime?: number;
    live: boolean;
    // The channel picture's https URL, or "". Since version 4.
    avatar?: string;
}

// An emote in a chat message: code point indexes into its text, end included.
interface WiiUChatEmote {
    start: number;
    end: number;
    id: string;
}

// One message for wiiu.chat.messages(), trimmed by the binding. deleted with an id takes that
// message away, with only a login all of that user's, with neither all of them.
interface WiiUChatMessage {
    id?: string;
    login?: string;
    display?: string;
    // "#rrggbb", or the app picks one.
    color?: string;
    badges?: string[];
    // Badge pictures: https URLs on static-cdn.jtvnw.net, at most 6 of up to 256 characters;
    // one that doesn't fit is left out. Since version 5.
    badgeUrls?: string[];
    text?: string;
    emotes?: WiiUChatEmote[];
    first?: boolean;
    reply?: { display: string; text: string } | null;
    deleted?: boolean;
    action?: boolean;
}

// One emote for wiiu.chat.emotes(), trimmed by the binding. Missing strings become "".
interface WiiUChatEmoteEntry {
    id: string;
    name: string;
    set?: string;
    owner?: string;
    type?: string;
}

// A list of emotes for wiiu.chat.emotes(). An empty emotes with a reason tells the app the list failed.
interface WiiUChatEmotes {
    list: "global" | "channel";
    emotes: WiiUChatEmoteEntry[];
    reason?: string;
}

interface WiiUChat {
    readonly version: 6;
    // true when the app put its chat screen up on the GamePad.
    start(): boolean;
    // null once the page leaves the channel or the stream ends.
    update(info: WiiUChatInfo | null): void;
    // Oldest first, at most 30 taken a call. Since version 2.
    messages(list: WiiUChatMessage[]): void;
    // At most 1000 emotes a call. Since version 3.
    emotes(o: WiiUChatEmotes): void;
    // Why Twitch refused the last message, at most 160 characters, shown above the Send bar for a
    // few seconds. An empty string takes it away. Since version 6.
    notice(text: string): void;
}

interface WiiUTrailer {
    readonly version: 1;
    // A request number from 1, or 0 for an id that isn't 11 of A-Z a-z 0-9 - _.
    resolve(videoId: string): number;
    // The latest request's source didn't start. false for any other request.
    step(request: number, why?: string): boolean;
    cancel(request: number): void;
}

// The detail of the "wiiutrailer" event the app sends to window.
type WiiUTrailerAnswer =
    | {
          readonly request: number;
          readonly type: "play";
          readonly src: string;
          readonly kind: "mp4" | "hls";
          readonly itag: string;
          readonly client: string;
          readonly title: string;
          readonly length: number;
          readonly steps: number;
      }
    | { readonly request: number; readonly type: "error"; readonly message: string; readonly refused: boolean };

type WiiUPlayerState = "idle" | "loading" | "ready" | "playing" | "paused" | "buffering" | "ended" | "error";
type WiiUPlayerEvent = "state" | "quality" | "volume" | "time" | "ad" | "caption";

interface WiiUPlayerQuality {
    readonly name: string;
    readonly bandwidth: number;
    readonly width: number;
    readonly height: number;
    readonly frameRate: number;
}

interface WiiUPlayer {
    attach(element: Element): void;
    detach(): void;
    load(url: string, startTime?: number): void;
    unload(): void;
    play(): void;
    pause(): void;
    seek(seconds: number): void;
    setQuality(index: number): void;
    readonly state: WiiUPlayerState;
    readonly paused: boolean;
    readonly currentTime: number;
    readonly duration: number;
    readonly buffered: [number, number][];
    readonly qualities: WiiUPlayerQuality[];
    readonly quality: number;
    readonly autoQuality: boolean;
    readonly videoWidth: number;
    readonly videoHeight: number;
    readonly error: { status: number; url: string; body: string; message: string } | null;
    readonly ad: { rollType: string; podPosition: number; podLength: number; duration: number; startTime: number } | null;
    readonly reconnecting: boolean;
    readonly caption: { text: string; startTime: number } | null;
    volume: number;
    muted: boolean;
    onevent?: (type: WiiUPlayerEvent) => void;
}

type WiiUSoundName =
    | "touchOn" | "cancel" | "decide" | "button" | "select" | "enter" | "back" | "scrollTick" | "scrollEnd"
    | "error" | "check" | "finish" | "favoriteSet" | "favoriteUnset" | "next" | "previous" | "tab" | "close"
    | "waiting" | "keyboardOpen" | "keyboardOk" | "keyboardCancel";

interface WiiUSound {
    readonly names: readonly WiiUSoundName[];
    play(name: WiiUSoundName, options?: { target?: "tv" | "remote" | "both"; channel?: 0 | 1 | 2 | 3 }): boolean;
    speakers(): readonly number[];
    mute(on?: boolean): void;
}

type WiiURumblePattern = "hover" | "select" | "connect" | "error";

interface WiiURemote {
    readonly channel: number;
    readonly kind: "remote" | "nunchuk" | "classic" | "pro";
    readonly battery: number | null;
    readonly charging: boolean;
    readonly rumble: boolean;
    readonly speaker: boolean;
}

interface WiiUInput {
    remotes(): readonly WiiURemote[];
    rumble(options: { channel?: number; pattern: WiiURumblePattern }): boolean;
    rumble(options: { channel?: number; on: number; off?: number; count?: number }): boolean;
    readonly patterns: readonly WiiURumblePattern[];
}

interface WiiUIdleCard {
    title?: string;
    artist?: string;
    album?: string;
    artUrl?: string;
}

interface WiiUIdle {
    readonly version: 1;
    readonly state: "active" | "screensaver";
    keepAwake(on?: boolean): void;
    setCard(card: WiiUIdleCard): void;
    onchange: ((state: "active" | "screensaver") => void) | null;
}

interface WiiUDiscoveryOptions {
    protocol?: "udp" | "udp-json";
    port: number;
    probe: string;
    timeoutMs?: number;
    intervalMs?: number;
}

interface WiiUDiscovery {
    readonly version: 1;
    start(options: WiiUDiscoveryOptions): boolean;
    stop(): void;
    readonly running: boolean;
    // Seconds until another start, 0 when available now, -1 with no refill.
    readonly nextStartSeconds: number;
    onevent?: (type: "answer" | "done" | "error", detail: any) => void;
}

interface WiiUConnect {
    readonly version: number;
    readonly snapshot: any;
    play(): boolean;
    pause(): boolean;
    next(): boolean;
    previous(): boolean;
    forgetAccount(): boolean;
    seek(ms: number): boolean;
    shuffle(on: boolean): boolean;
    repeat(mode: "off" | "context" | "track"): boolean;
    like(uri: string, on: boolean): boolean;
    playContext(context: string, track: string): boolean;
    addToQueue(track: string): boolean;
    playNext(uri: string): boolean;
    removeFromQueue(uid: string): boolean;
    playQueued(uid: string): boolean;
    moveInQueue(uid: string, places: number): boolean;
    clearQueue(): boolean;
    transfer(deviceId?: string): boolean;
    sleepTimer(minutes: number): boolean;
    pairWithCode(on?: boolean): boolean;
    setSetting(name: "quality" | "normalize" | "lyrics", value: number): boolean;
    retryNow(): boolean;
    video(on?: boolean): boolean;
    catalog(kind: string, args?: object): number;
    onevent?: (type: string, detail: any) => void;
}

interface WiiUVideoPlayer {
    viewMode: 0 | 1;
    end(): boolean;
}

type WiiUGamepadButton =
    | "A" | "B" | "X" | "Y" | "Left" | "Right" | "Up" | "Down" | "L" | "R" | "ZL" | "ZR"
    | "Plus" | "Minus" | "LeftStickPress" | "RightStickPress";

interface WiiUGamepadSticks {
    left: { x: number; y: number };
    right: { x: number; y: number };
}

interface WiiUGamepadEvent {
    readonly type: "buttondown" | "buttonup" | "stick";
    readonly button: WiiUGamepadButton | null;
    readonly pressed: number;
    readonly sticks: WiiUGamepadSticks;
}

interface WiiUGamepad {
    readonly buttons: Record<WiiUGamepadButton, boolean>;
    readonly pressed: number;
    readonly sticks: WiiUGamepadSticks;
    onbuttondown: ((event: WiiUGamepadEvent) => void) | null;
    onbuttonup: ((event: WiiUGamepadEvent) => void) | null;
    onstick: ((event: WiiUGamepadEvent) => void) | null;
    addEventListener(type: "buttondown" | "buttonup" | "stick", listener: (event: WiiUGamepadEvent) => void): void;
    removeEventListener(type: "buttondown" | "buttonup" | "stick", listener: (event: WiiUGamepadEvent) => void): void;
    setMapping(name: string, action: string): boolean;
    releaseKeys(toApp?: boolean): boolean;
}

interface WiiU {
    readonly version?: WiiUVersion;
    readonly capabilities?: WiiUCapabilities;
    has?(name: WiiUCapabilityName): boolean;
    readonly foreground?: boolean;
    readonly exit?: () => void;
    readonly app?: WiiUApp;
    readonly cookies?: WiiUCookies;
    readonly chat?: WiiUChat;
    readonly wake?: WiiUWake;
    readonly community?: WiiUCommunity;
    readonly trailer?: WiiUTrailer;
    readonly player?: WiiUPlayer;
    readonly sound?: WiiUSound;
    readonly input?: WiiUInput;
    readonly idle?: WiiUIdle;
    readonly discovery?: WiiUDiscovery;
    readonly connect?: WiiUConnect;
    readonly videoplayer?: WiiUVideoPlayer;
    readonly gamepad?: WiiUGamepad;
}

interface WiiUForegroundEvent extends CustomEvent<{ foreground: boolean }> {}
interface WiiUIdleEvent extends CustomEvent<{ state: "active" | "screensaver" }> {}
interface WiiUCommunityPendingEvent extends CustomEvent<{ readonly pending: boolean }> {}

interface WindowEventMap {
    wiiuforeground: WiiUForegroundEvent;
    wiiususpend: CustomEvent;
    wiiuresume: CustomEvent;
    wiiuidle: WiiUIdleEvent;
    wiiucommunitypending: WiiUCommunityPendingEvent;
}

interface HTMLVideoElementEventMap {
    wiiu_videoplayer_end: Event;
}

interface Window {
    readonly wiiu?: WiiU;
}
