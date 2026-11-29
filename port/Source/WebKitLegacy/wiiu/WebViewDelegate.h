#pragma once
#include <functional>
#include <wtf/text/WTFString.h>
#include <wtf/Vector.h>
#include <WebCore/IntRect.h>
#include <WebCore/FrameLoaderClient.h>
#include <WebCore/ContextMenuItem.h>
#include <WebCore/NotificationClient.h>


namespace WebCore {
	class Page;
	class WindowFeatures;
	class ResourceError;
	class ResourceRequest;
    class ResourceHandle;
	class FileChooser;
	class ResourceResponse;
	class AuthenticationChallenge;
	class HitTestResult;
	class SharedBuffer;
	class Element;
	class ResourceResponse;
    class Storage;
};

namespace WebKit {
	class PopupMenuMorphOS;
};

enum class WebViewDelegateOpenWindowMode
{
	Default,
	BackgroundTab,
	NewWindow
};

struct WebViewDelegate
{
	std::function<void(bool force)>   _fInvalidate;
	std::function<void(int, int)>     _fScroll;
	std::function<void(int, int)>     _fSetDocumentSize;
	std::function<void()>             _fActivateNext;
	std::function<void()>             _fActivatePrevious;
	std::function<void()>             _fGoActive;
	std::function<void()>             _fGoInactive;
	std::function<void()>             _fZoomChangedByWheel;

	std::function<WTF::String(const WTF::String&)>       _fUserAgentForURL;
	std::function<void(const WTF::String&)>              _fChangedTitle;
	std::function<void(const WTF::String&)>              _fChangedURL;
	// A main-frame navigation starts, and later it's over, loaded or failed.
	std::function<void(void)>                            _fDidStartLoading;
	std::function<void(void)>                            _fDidStopLoading;
	std::function<void(void)>                            _fHistoryChanged;
	std::function<void(const WebCore::ResourceError &)>  _fDidFailWithError;
	// The main frame finished loading an HTTP error status (400 and up) with no body.
	std::function<void(const WTF::URL&, int status)>     _fHTTPErrorEmpty;
	std::function<bool(const WebCore::ResourceRequest&)> _fCanHandleRequest;
	std::function<void()>                                _fDidLoadInsecureContent;
	std::function<bool(const WTF::URL& url, bool newWindow, bool isTopSite)> _fShouldNavigateToURL;
	// Going back to or reloading a page that answered a form would send it again. The embedding
	// answers with Use or Ignore, there or later.
	std::function<void(WebCore::FramePolicyFunction&&)> _fFormResubmission;
	// WebCore dropped the policy question the main frame had out, so the answer is no longer wanted.
	std::function<void()> _fPolicyCancelled;
	std::function<void(const WebCore::ResourceResponse&, bool requsestWithAuth)> _fDidReceiveResponse;

	// The url, the features, whether a click or key is behind the request, and whether the asking
	// page is the one showing.
	std::function<bool(const WTF::String&, const WebCore::WindowFeatures&, bool userGesture, bool askerVisible)> _fCanOpenWindow;
	std::function<WebCore::Page*(void)>                                          _fDoOpenWindow;
	std::function<void(const WTF::URL& url, WebViewDelegateOpenWindowMode mode)> _fNewTabWindow;
	
	// A <select> list opened over the box. The embedding reads the list from the popup's client and
	// answers with its choose(), there or later. _fPopupClosed says the page closed it first.
	std::function<void(WebKit::PopupMenuMorphOS&, const WebCore::IntRect&)> _fPopup;
	std::function<void(WebKit::PopupMenuMorphOS&)> _fPopupClosed;
	std::function<bool(const WebCore::IntPoint&, const WTF::Vector<WebCore::ContextMenuItem> &items, const WebCore::HitTestResult &hitTest)> _fContextMenu;

	std::function<void(const WTF::String&url, const WTF::String&message, int level, unsigned int line, unsigned int column)>        _fConsole;
	
	std::function<void(const WTF::URL &download, const WTF::String &suggestedName)>     _fDownload;
	std::function<void(WebCore::ResourceHandle*, const WebCore::ResourceRequest&,
		const WebCore::ResourceResponse&)>                                              _fDownloadFromResource;
	std::function<void(const WebCore::ResourceResponse& response,
		const WebCore::ResourceRequest& request, const WTF::String& downloadAttribute, WebCore::FramePolicyFunction&& function)> _fDownloadAsk;
	// A PDF for the top frame, instead of _fDownloadAsk or showing it as text. The embedding answers
	// with Use or Ignore.
	std::function<void(const WebCore::ResourceRequest& request, WebCore::FramePolicyFunction&& function)> _fPdfAsk;
	
	std::function<void(const WTF::String &)>                                      _fAlert;
	std::function<bool(const WTF::String &)>                                      _fConfirm;
	// The page has unsaved work and asks whether to leave. Unset, it leaves without asking.
	std::function<bool(const WTF::String &)>                                      _fBeforeUnload;
	std::function<bool(const WTF::String &, const WTF::String &, WTF::String &) > _fPrompt;
	std::function<void(WebCore::FileChooser&)>                                    _fFile;

	std::function<void()>                                           _fHasAutofill;
	std::function<void(const WTF::String &l, const WTF::String &p)> _fStoreAutofill;
	
	std::function<bool(const WebCore::AuthenticationChallenge&)>    _fAuthChallenge;
	
	std::function<void(int)> _fSetCursor;
	
	std::function<void(void)>  _fProgressStarted;
	std::function<void(float)> _fProgressUpdated;
	std::function<void(void)>  _fProgressFinished;
	
	std::function<void(const WTF::URL &url)> _fHoveredURLChanged;
    std::function<void(const WTF::URL &url, const WTF::String& tooltip)> _fTooltipChanged;

	std::function<bool(const WTF::URL &url)> _fFavIconLoad;
	std::function<void(RefPtr<WebCore::SharedBuffer>&&, const WTF::URL &url)> _fFavIconLoaded;

	std::function<void(void)> _fPrint;
	
	std::function<void(void)> _fUndoRedoChanged;
    std::function<void(void)> _fTextChanged;

	std::function<void(void)> _fEnterFullscreen;
	std::function<void(void)> _fExitFullscreen;

	std::function<void(int atX, int atY, int w, int h)> _fOpenDragWindow;
	std::function<void(int atX, int atY)> _fMoveDragWindow;
	std::function<void(void)> _fCloseDragWindow;



#if ENABLE(NOTIFICATIONS)
	std::function<void(const WTF::URL &url, WebCore::NotificationClient::PermissionHandler&& callback)> _fRequestNotificationPermission;
	enum class NotificationPermission {
		Default, Grant, Deny
	};
	std::function<NotificationPermission(const WTF::URL &url)> _fCheckNotificationPermission;
	std::function<void(WebCore::NotificationData&& notification)> _fShowNotification;
	std::function<void(WebCore::NotificationData&& notification)> _fHideNotification;
#endif

    std::function<void(WebCore::Storage*)> _fLocalStorageCreated;

	// The main frame's window object for page script is new, before any of the page's script runs.
	std::function<void()> _fDidClearMainWindowObject;
	// A text field took focus, or the one that had it lost it (nullptr).
	std::function<void(WebCore::Element*)> _fTextFieldFocusChanged;
	// The page asked to close its window, from script. Nothing closes unless the app does it.
	std::function<void()> _fCloseWindow;

	void clearDelegateCallbacks() {
		_fInvalidate = nullptr;
		_fScroll = nullptr;
		_fSetDocumentSize = nullptr;
		_fActivateNext = nullptr;
		_fActivatePrevious = nullptr;
		_fGoActive = nullptr;
		_fGoInactive = nullptr;
		_fZoomChangedByWheel = nullptr;
		_fUserAgentForURL = nullptr;
		_fChangedTitle = nullptr;
		_fChangedURL = nullptr;
		_fDidStartLoading = nullptr;
		_fDidStopLoading = nullptr;
		_fCanOpenWindow = nullptr;
		_fDoOpenWindow = nullptr;
		_fPopup = nullptr;
		_fPopupClosed = nullptr;
		_fContextMenu = nullptr;
		_fHistoryChanged = nullptr;
		_fConsole = nullptr;
		_fDidFailWithError = nullptr;
		_fHTTPErrorEmpty = nullptr;
		_fCanHandleRequest = nullptr;
		_fDownload = nullptr;
		_fDidLoadInsecureContent = nullptr;
		_fAlert = nullptr;
		_fConfirm = nullptr;
		_fBeforeUnload = nullptr;
		_fPrompt = nullptr;
		_fFile = nullptr;
		_fDownloadAsk = nullptr;
		_fPdfAsk = nullptr;
		_fDownloadFromResource = nullptr;
		_fHasAutofill = nullptr;
		_fStoreAutofill = nullptr;
		_fNewTabWindow = nullptr;
		_fSetCursor = nullptr;
		_fAuthChallenge = nullptr;
		_fProgressStarted = nullptr;
		_fProgressUpdated = nullptr;
		_fProgressFinished = nullptr;
		_fHoveredURLChanged = nullptr;
        _fTooltipChanged = nullptr;
		_fFavIconLoaded = nullptr;
		_fFavIconLoad = nullptr;
		_fPrint = nullptr;
		_fUndoRedoChanged = nullptr;
        _fTextChanged = nullptr;
		_fShouldNavigateToURL = nullptr;
		_fFormResubmission = nullptr;
		_fPolicyCancelled = nullptr;
		_fEnterFullscreen = nullptr;
		_fExitFullscreen = nullptr;
		_fDidReceiveResponse = nullptr;
		_fOpenDragWindow = nullptr;
		_fMoveDragWindow = nullptr;
		_fCloseDragWindow = nullptr;
        _fLocalStorageCreated = nullptr;
		_fDidClearMainWindowObject = nullptr;
		_fTextFieldFocusChanged = nullptr;
		_fCloseWindow = nullptr;
#if ENABLE(NOTIFICATIONS)
		_fRequestNotificationPermission = nullptr;
		_fCheckNotificationPermission = nullptr;
		_fShowNotification = nullptr;
		_fHideNotification = nullptr;
#endif
	};
	
	WebViewDelegate() { clearDelegateCallbacks(); };
};
