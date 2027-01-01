/*
 * Copyright (C) 2010-2018 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "WebKit.h"
#include "WebFrameLoaderClient.h"
#include "WebFrame.h"
#include "WebPage.h"
#include "WebProcess.h"
#include "WebDocumentLoader.h"
#include "WebFrameNetworkingContext.h"
#include "LocalAccess.h"

#include <JavaScriptCore/APICast.h>
#include <JavaScriptCore/JSObject.h>
#include <WebCore/CachedFrame.h>
#include <WebCore/CertificateInfo.h>
#include <WebCore/Chrome.h>
#include <WebCore/DOMWrapperWorld.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/FormState.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/FrameLoadRequest.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/FrameLoaderTypes.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/HTMLFormElement.h>
#include <WebCore/HistoryController.h>
#include <WebCore/HistoryItem.h>
#include <WebCore/MIMETypeRegistry.h>
#include <WebCore/MouseEvent.h>
#include <WebCore/NotImplemented.h>
#include <WebCore/Page.h>
#include <WebCore/PluginData.h>
#include <WebCore/PluginDocument.h>
#include <WebCore/PolicyChecker.h>
#include <WebCore/ProgressTracker.h>
#include <WebCore/ResourceError.h>
#include <WebCore/ResourceRequest.h>
#include <WebCore/ScriptController.h>
#include <WebCore/SecurityOriginData.h>
#include <WebCore/Settings.h>
#include <WebCore/SubframeLoader.h>
#include <WebCore/UIEventWithKeyState.h>
#include <WebCore/UserAgent.h>
#include <WebCore/Widget.h>
#include <WebCore/WindowFeatures.h>
#include <WebCore/CertificateInfo.h>
#include <WebCore/AuthenticationChallenge.h>
#include <WebCore/AuthenticationClient.h>
#include <WebCore/BitmapImage.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/ProcessID.h>
#include <wtf/ProcessPrivilege.h>
#include <coreinit/debug.h>
#include <cstdlib>
#include <wtf/MonotonicTime.h>
#include <wtf/text/MakeString.h>

#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"

namespace WebKit {
using namespace WebCore;

WebFrameLoaderClient::WebFrameLoaderClient(WebCore::FrameLoader& loader, WebFrame& frame)
    : WebCore::LocalFrameLoaderClient(loader)
    , m_frame(frame)
    , m_didCompletePageTransition(false)
    , m_frameCameFromPageCache(false)
{
}

WebFrameLoaderClient::~WebFrameLoaderClient()
{
	m_frame->invalidate();
}

#if ENABLE(RESOURCE_LOAD_STATISTICS)
void WebFrameLoaderClient::setHasFrameSpecificStorageAccess(FrameSpecificStorageAccessIdentifier&& frameSpecificStorageAccessIdentifier )
{
    ASSERT(!m_frameSpecificStorageAccessIdentifier);

    m_frameSpecificStorageAccessIdentifier = WTFMove(frameSpecificStorageAccessIdentifier);
}
#endif

bool WebFrameLoaderClient::hasHTMLView() const
{
    return true;
}

bool WebFrameLoaderClient::hasWebView() const
{
    return m_frame->page();
}

void WebFrameLoaderClient::makeRepresentation(DocumentLoader*)
{
    notImplemented();
}

void WebFrameLoaderClient::forceLayoutForNonHTML()
{
    notImplemented();
}

void WebFrameLoaderClient::setCopiesOnScroll()
{
    notImplemented();
}

void WebFrameLoaderClient::detachedFromParent2()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    notImplemented();

#if ENABLE(RESOURCE_LOAD_STATISTICS)
    if (m_frameSpecificStorageAccessIdentifier) {
        WebProcess::singleton().ensureNetworkProcessConnection().connection().send(Messages::NetworkConnectionToWebProcess::RemoveStorageAccessForFrame(
            m_frameSpecificStorageAccessIdentifier->sessionID, m_frameSpecificStorageAccessIdentifier->frameID, m_frameSpecificStorageAccessIdentifier->pageID), 0);
        m_frameSpecificStorageAccessIdentifier = WTF::nullopt;
    }
#endif
}

void WebFrameLoaderClient::detachedFromParent3()
{
    notImplemented();
}

static double loadWatchNow()
{
    return MonotonicTime::now().secondsSinceEpoch().milliseconds();
}

void WebFrameLoaderClient::assignIdentifierToInitialRequest(WebCore::ResourceLoaderIdentifier identifier, WebCore::IsMainResourceLoad isMain, DocumentLoader* loader, const ResourceRequest& request)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;
    // Host and path only: a query can carry a token.
    if (isMain == WebCore::IsMainResourceLoad::Yes && m_frame->isMainFrame())
        webPage->loadWatch().reset(loadWatchNow());
    auto where = makeString(request.url().host(), request.url().path()).utf8();
    webPage->loadWatch().started(identifier.toRawValue(), std::string(where.data(), where.length()), loadWatchNow());

//    bool pageIsProvisionallyLoading = false;
//    if (FrameLoader* frameLoader = loader ? loader->frameLoader() : nullptr)
//        pageIsProvisionallyLoading = frameLoader->provisionalDocumentLoader() == loader;

//    webPage->injectedBundleResourceLoadClient().didInitiateLoadForResource(*webPage, *m_frame, identifier, request, pageIsProvisionallyLoading);
}

void WebFrameLoaderClient::dispatchWillSendRequest(DocumentLoader* loader, WebCore::ResourceLoaderIdentifier, ResourceRequest& request, const ResourceResponse&)
{
	// The ad filter. It leaves the page's own document alone, and empties the request of anything it
	// stops, which WebCore takes as a canceled load.
	if (!loader || request.isNull() || (request.requester() == ResourceRequestRequester::Main && m_frame->isMainFrame()))
		return;
	auto* page = m_frame->coreFrame() ? m_frame->coreFrame()->page() : nullptr;
	auto mainHost = page ? page->mainFrameURL().host().toString().utf8() : CString();
	if (!WebProcess::singleton().shouldAllowRequest(request.url().string().utf8().data(), mainHost.data(), *loader))
		request = { };
}

bool WebFrameLoaderClient::shouldUseCredentialStorage(DocumentLoader*, WebCore::ResourceLoaderIdentifier identifier)
{
    return true;
}

void WebFrameLoaderClient::dispatchDidReceiveAuthenticationChallenge(DocumentLoader*, WebCore::ResourceLoaderIdentifier identifier, const AuthenticationChallenge& challenge)
{
    WebPage* webPage = m_frame->page();
    if (webPage && webPage->_fAuthChallenge)
    {
		if (webPage->_fAuthChallenge(challenge))
			return;
	}
//	dprintf("challenge at %s\n", challenge.failureResponse().url().string().utf8().data());
	challenge.authenticationClient()->receivedCancellation(challenge);
}

void WebFrameLoaderClient::dispatchDidReceiveResponse(DocumentLoader* loader, WebCore::ResourceLoaderIdentifier identifier, const ResourceResponse& response)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

	bool hadAuth =loader->request().httpHeaderField(HTTPHeaderName::Authorization).length() > 0;

	if (webPage->_fDidReceiveResponse)
		webPage->_fDidReceiveResponse(response, hadAuth);
}

void WebFrameLoaderClient::dispatchDidReceiveContentLength(DocumentLoader*, WebCore::ResourceLoaderIdentifier identifier, int dataLength)
{
}

void WebFrameLoaderClient::dispatchDidFinishLoading(DocumentLoader*, WebCore::IsMainResourceLoad, WebCore::ResourceLoaderIdentifier identifier)
{
    notImplemented();
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;
    webPage->loadWatch().finished(identifier.toRawValue(), false, loadWatchNow());

}

void WebFrameLoaderClient::dispatchDidFailLoading(DocumentLoader*loader, WebCore::IsMainResourceLoad, WebCore::ResourceLoaderIdentifier identifier, const ResourceError& error)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;
    webPage->loadWatch().finished(identifier.toRawValue(), true, loadWatchNow());

}

bool WebFrameLoaderClient::dispatchDidLoadResourceFromMemoryCache(DocumentLoader*, const ResourceRequest&, const ResourceResponse&, int /*length*/)
{
    notImplemented();
    return false;
}

void WebFrameLoaderClient::dispatchDidDispatchOnloadEvents()
{
    notImplemented();
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    // Notify the bundle client.
//    webPage->injectedBundleLoaderClient().didHandleOnloadEventsForFrame(*webPage, *m_frame);
}

void WebFrameLoaderClient::dispatchDidReceiveServerRedirectForProvisionalLoad()
{
}

void WebFrameLoaderClient::dispatchDidChangeProvisionalURL()
{
	// do not send url updates from here!
}

void WebFrameLoaderClient::dispatchDidCancelClientRedirect()
{
}

void WebFrameLoaderClient::dispatchWillPerformClientRedirect(const URL& url, double interval, WallTime fireDate, LockBackForwardList lockBackForwardList)
{
}

void WebFrameLoaderClient::dispatchDidChangeLocationWithinPage()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

	if (m_frame->isMainFrame() && webPage->_fChangedURL)
	{
		webPage->_fChangedURL(m_frame->coreFrame()->document()->url().string());
	}
	webPage->clearAutofillElements();
//    auto navigationID = static_cast<WebDocumentLoader&>(*m_frame->coreFrame()->loader().documentLoader()).navigationID();
}

void WebFrameLoaderClient::dispatchDidChangeMainDocument()
{

    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;
	webPage->clearAutofillElements();

	m_didSendFormEvent = false;

/* NO! it's the old url there
	if (m_frame->isMainFrame() && webPage->_fChangedURL && m_frame->coreFrame() && m_frame->coreFrame()->document())
	{
		webPage->_fChangedURL(m_frame->coreFrame()->document()->url().string());
	}
*/
}

void WebFrameLoaderClient::dispatchWillChangeDocument(const URL& currentUrl, const URL& newUrl)
{
// would change url for direct clicks into downloadable content
}

void WebFrameLoaderClient::dispatchDidPushStateWithinPage()
{
	WebPage* webPage = m_frame->page();
    if (webPage)
	{
		if (m_frame->isMainFrame() && webPage->_fChangedURL)
		{
			webPage->_fChangedURL(m_frame->coreFrame()->document()->url().string());
		}
	}
}

void WebFrameLoaderClient::dispatchDidReplaceStateWithinPage()
{
	WebPage* webPage = m_frame->page();
    if (webPage)
	{
		if (m_frame->isMainFrame() && webPage->_fChangedURL)
		{
			webPage->_fChangedURL(m_frame->coreFrame()->document()->url().string());
		}
	}
}

void WebFrameLoaderClient::dispatchDidPopStateWithinPage()
{
	WebPage* webPage = m_frame->page();
    if (webPage)
	{
		if (m_frame->isMainFrame() && webPage->_fChangedURL)
		{
			webPage->_fChangedURL(m_frame->coreFrame()->document()->url().string());
		}
	}
}

void WebFrameLoaderClient::dispatchWillClose()
{
    notImplemented();
}

void WebFrameLoaderClient::dispatchDidExplicitOpen(const URL&, const String& /* mimeType */)
{
    notImplemented();

    auto* webPage = m_frame->page();
    if (!webPage)
        return;
}

void WebFrameLoaderClient::dispatchDidStartProvisionalLoad()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    m_bodyBytes = 0;

#if ENABLE(FULLSCREEN_API)
    if (webPage->isFullscreen())
        webPage->clearFullscreenElement();
#endif

    webPage->didStartLoad(m_frame);
}

static constexpr unsigned maxTitleLength = 1000; // Closest power of 10 above the W3C recommendation for Title length.

void WebFrameLoaderClient::dispatchDidReceiveTitle(const StringWithDirection& title)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    auto truncatedTitle = truncateFromEnd(title, maxTitleLength);

	if (m_frame->isMainFrame() && webPage->_fChangedTitle)
		webPage->_fChangedTitle(truncatedTitle.string);

}

void WebFrameLoaderClient::dispatchDidCommitLoad(std::optional<HasInsecureContent> hasInsecureContent, std::optional<WebCore::UsedLegacyTLS>, std::optional<WebCore::WasPrivateRelayed>)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    WebDocumentLoader& documentLoader = static_cast<WebDocumentLoader&>(*m_frame->coreFrame()->loader().documentLoader());

    webPage->didCommitLoad(m_frame);
    m_didSendFormEvent = false;

	if (m_frame->isMainFrame() && webPage->_fChangedURL)
	{
		webPage->_fChangedURL(documentLoader.url().string());
	}
	
	if ((hasInsecureContent && hasInsecureContent.value() == HasInsecureContent::Yes) && m_frame->isMainFrame() && webPage->_fDidLoadInsecureContent)
	{
		webPage->_fDidLoadInsecureContent();
	}

	webPage->clearAutofillElements();

}

void WebFrameLoaderClient::dispatchDidFailProvisionalLoad(const ResourceError& error, WillContinueLoading willContinueLoading, WebCore::WillInternallyHandleFailure)
{
}

void WebFrameLoaderClient::dispatchDidFailLoad(const ResourceError& error)
{
}

void WebFrameLoaderClient::dispatchDidFinishDocumentLoad()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    webPage->didFinishDocumentLoad(m_frame);
}

void WebFrameLoaderClient::dispatchDidFinishLoad()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    // An HTTP error answer with no body has nothing to show, so the embedding gets to draw its error page.
    if (webPage->_fHTTPErrorEmpty && m_frame->isMainFrame() && !m_bodyBytes && m_frame->coreFrame()) {
        auto* loader = m_frame->coreFrame()->loader().documentLoader();
        if (loader && loader->response().httpStatusCode() >= 400)
            webPage->_fHTTPErrorEmpty(loader->response().url(), loader->response().httpStatusCode());
    }

    webPage->didFinishLoad(m_frame);
}

void WebFrameLoaderClient::dispatchDidReachLayoutMilestone(OptionSet<WebCore::LayoutMilestone> milestones)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    if (milestones & WebCore::LayoutMilestone::DidFirstVisuallyNonEmptyLayout) {
        if (m_frame->isMainFrame() && !m_didCompletePageTransition && !webPage->corePage()->settings().suppressesIncrementalRendering()) {
            RELEASE_LOG(Layout, "%p - WebFrameLoaderClient::dispatchDidReachLayoutMilestone: dispatching didCompletePageTransition, page = %p", this, webPage);
            webPage->didCompletePageTransition();
            m_didCompletePageTransition = true;
        }
    }
}

void WebFrameLoaderClient::dispatchDidLayout()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;
}

LocalFrame* WebFrameLoaderClient::dispatchCreatePage(const NavigationAction& navigationAction, WebCore::NewFrameOpenerPolicy newFrameOpenerPolicy)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return nullptr;

    // Just call through to the chrome client.
    WebCore::WindowFeatures windowFeatures;
    windowFeatures.noopener = newFrameOpenerPolicy == WebCore::NewFrameOpenerPolicy::Suppress;
    auto newPage = webPage->corePage()->chrome().createWindow(*m_frame->coreFrame(), { }, windowFeatures, navigationAction);
    if (!newPage)
        return nullptr;
	
    return downcast<LocalFrame>(&newPage->mainFrame());
}

void WebFrameLoaderClient::dispatchShow()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

//    webPage->show();
}

// The server's type, or the path extension's when the server's is empty, octet-stream or
// text/plain, is exactly application/pdf.
static bool isPDF(const ResourceResponse& response, const ResourceRequest& request)
{
	String type = response.mimeType();
	if (type.isEmpty() || type == "application/octet-stream"_s || type == "text/plain"_s)
		type = MIMETypeRegistry::mimeTypeForPath(request.url().path());
	return type == "application/pdf"_s;
}

void WebFrameLoaderClient::dispatchDecidePolicyForResponse(const ResourceResponse& response, const ResourceRequest& request, const String& downloadAttribute, WebCore::FramePolicyFunction&& function)
{
    WebPage* webPage = m_frame->page();

    if (!webPage) {
        function(WebCore::PolicyAction::Ignore);
        return;
    }

    if (!request.url().string()) {
        function(WebCore::PolicyAction::Use);
        return;
    }

	// A top frame PDF under status 400 goes to _fPdfAsk, attachment or not.
	if (webPage->_fPdfAsk && m_frame->isMainFrame() && response.httpStatusCode() < 400 && isPDF(response, request))
	{
		webPage->_fPdfAsk(request, std::move(function));
		return;
	}

	// undisplayable mime AND this is a top navigation - meaning the url the user clicked on or typed in
	if (response.isAttachment() || (!canShowMIMEType(response.mimeType()) && !response.mimeType().isNull() && request.isTopSite()))
	{
		// should we download this??
		if (webPage->_fDownloadAsk)
		{
			webPage->_fDownloadAsk(response, request, downloadAttribute, std::move(function));
			return;
		}
        function(PolicyAction::Ignore);
		return;
	}

    function(PolicyAction::Use);
}

void WebFrameLoaderClient::dispatchDecidePolicyForNewWindowAction(const NavigationAction& navigationAction, const ResourceRequest& request,
    FormState* formState, const String& frameName, std::optional<WebCore::HitTestResult>&&, FramePolicyFunction&& function)
{
    WebPage* webPage = m_frame->page();
    if (!webPage) {
        function(PolicyAction::Ignore);
        return;
    }

	if (webPage && webPage->_fShouldNavigateToURL)
	{
		if (!webPage->_fShouldNavigateToURL(request.url(), true, true))
		{
            function(PolicyAction::Ignore);
			return;
		}
	}

    function(PolicyAction::Use);
}

void WebFrameLoaderClient::applyToDocumentLoader(WebsitePoliciesData&& websitePolicies)
{
    auto* coreFrame = m_frame->coreFrame();
    if (!coreFrame)
        return;

	notImplemented();
}

void WebFrameLoaderClient::dispatchDecidePolicyForNavigationAction(const WebCore::NavigationAction& navigationAction, const WebCore::ResourceRequest& request, const WebCore::ResourceResponse& redirectResponse, WebCore::FormState* formState, const String&, std::optional<WebCore::NavigationIdentifier> navigationIdentifier, std::optional<WebCore::HitTestResult>&&, bool, WebCore::IsPerformingHTTPFallback, WebCore::SandboxFlags, WebCore::PolicyDecisionMode, WebCore::FramePolicyFunction&& function)
{
    WebPage* webPage = m_frame->page();
    if (!webPage) {
        function(PolicyAction::Ignore);
        return;
    }

    if (webPage && webPage->_fShouldNavigateToURL)
    {
        if (!webPage->_fShouldNavigateToURL(request.url(), false, request.isTopSite()))
        {
            function(PolicyAction::Ignore);
            return;
        }
    }

    notImplemented();
    LOG(Loading, "WebProcess %i - dispatchDecidePolicyForNavigationAction to request url %s", getCurrentProcessID(), request.url().string().utf8().data());

    // Always ignore requests with empty URLs. 
    if (request.isEmpty()) {
        function(PolicyAction::Ignore);
        return;
    }

	if (navigationAction.type() == NavigationType::FormResubmitted && m_frame->isMainFrame() && webPage->_fFormResubmission)
	{
		webPage->_fFormResubmission(WTFMove(function));
		return;
	}

	String protocol = request.url().protocol().toString();

	if (redirectResponse.isAttachment() || navigationAction.downloadAttribute().length())
	{
		// should we download this??
		if (webPage->_fDownloadAsk)
		{
			webPage->_fDownloadAsk(redirectResponse, request, navigationAction.downloadAttribute().string(), std::move(function));
			return;
		}
        function(PolicyAction::Ignore);
		return;
	}

    function(PolicyAction::Use);
}

void WebFrameLoaderClient::cancelPolicyCheck()
{
    WebPage* webPage = m_frame->page();
    if (webPage && m_frame->isMainFrame() && webPage->_fPolicyCancelled)
        webPage->_fPolicyCancelled();
}

void WebFrameLoaderClient::dispatchUnableToImplementPolicy(const ResourceError& error)
{
}

void WebFrameLoaderClient::storeAutofillOnce(WebPage& webPage)
{
	if (m_didSendFormEvent || !webPage.hasAutofillElements() || !webPage._fStoreAutofill)
		return;
	WTF::String user, password;
	webPage.getAutofillElements(user, password);
	if (!password.isEmpty())
		webPage._fStoreAutofill(user, password);
	m_didSendFormEvent = true;
}

void WebFrameLoaderClient::dispatchWillSendSubmitEvent(Ref<FormState>&& formState)
{
    WebPage* webPage = m_frame->page();
    if (!webPage) {
        return;
    }

	storeAutofillOnce(*webPage);
}

void WebFrameLoaderClient::dispatchWillSubmitForm(FormState& formState, CompletionHandler<void()>&& completionHandler)
{
    WebPage* webPage = m_frame->page();
    if (!webPage) {
        completionHandler();
        return;
    }

	storeAutofillOnce(*webPage);

    completionHandler();
}

void WebFrameLoaderClient::revertToProvisionalState(DocumentLoader*)
{
    notImplemented();
}

void WebFrameLoaderClient::setMainDocumentError(DocumentLoader *documentLoader, const ResourceError& error)
{
    WebPage* webPage = m_frame->page();
    if (webPage && m_frame->isMainFrame())
    {

		if (webPage->_fChangedURL && documentLoader && error.type() != WebCore::ResourceErrorBase::Type::Cancellation && error.type() != WebCore::ResourceErrorBase::Type::Null)
		{
			WTF::String url = documentLoader->url().string();
			webPage->_fChangedURL(url);
		}

		webPage->didFailLoad(error);
		m_didSendFormEvent = false;
	}
}

void WebFrameLoaderClient::setMainFrameDocumentReady(bool)
{
}

void WebFrameLoaderClient::startDownload(const ResourceRequest& request, const String& suggestedName, FromDownloadAttribute)
{
	m_frame->startDownload(request, suggestedName);
}

void WebFrameLoaderClient::willChangeTitle(DocumentLoader*)
{
    notImplemented();
}

void WebFrameLoaderClient::didChangeTitle(DocumentLoader*)
{
    notImplemented();
}

void WebFrameLoaderClient::didRestoreFromBackForwardCache()
{
	m_frameCameFromPageCache = true;
}

void WebFrameLoaderClient::willReplaceMultipartContent()
{
	notImplemented();
}

void WebFrameLoaderClient::didReplaceMultipartContent()
{
	notImplemented();
}

void WebFrameLoaderClient::committedLoad(DocumentLoader* loader, const WebCore::SharedBuffer& data)
{
//	notImplemented();

    m_bodyBytes += data.size();
    loader->commitData(data);

    // A media document's element loads the file itself, so the page's own load of it stops here.
    auto* document = m_frame->coreFrame() ? m_frame->coreFrame()->document() : nullptr;
    if (document && document->isMediaDocument())
        loader->cancelMainResourceLoad(FrameLoader::cancelledError(loader->request()));
}

void WebFrameLoaderClient::finishedLoading(DocumentLoader* loader)
{
	notImplemented();
}

void WebFrameLoaderClient::updateGlobalHistory()
{
	notImplemented();

}

void WebFrameLoaderClient::updateGlobalHistoryRedirectLinks()
{
	notImplemented();
}

WebCore::ShouldGoToHistoryItem WebFrameLoaderClient::shouldGoToHistoryItem(WebCore::HistoryItem& item, WebCore::IsSameDocumentNavigation, WebCore::ProcessSwapDisposition) const
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return WebCore::ShouldGoToHistoryItem::No;
    return WebCore::ShouldGoToHistoryItem::Yes;
}

void WebFrameLoaderClient::shouldGoToHistoryItemAsync(WebCore::HistoryItem&, CompletionHandler<void(WebCore::ShouldGoToHistoryItem)>&&) const
{
}

void WebFrameLoaderClient::didDisplayInsecureContent()
{
    WebPage* webPage = m_frame->page();
    if (webPage && webPage->_fDidLoadInsecureContent)
		webPage->_fDidLoadInsecureContent();
}

void WebFrameLoaderClient::didRunInsecureContent(SecurityOrigin&)
{
    WebPage* webPage = m_frame->page();
    if (webPage && webPage->_fDidLoadInsecureContent)
		webPage->_fDidLoadInsecureContent();
}

/* void WebFrameLoaderClient::didDetectXSS(const URL&, bool)
{
    WebPage* webPage = m_frame->page();
    if (webPage)
		webPage->_fDidLoadInsecureContent();
} */

bool WebFrameLoaderClient::shouldFallBack(const ResourceError& error) const
{
    if (error.isCancellation())
        return false;
    return true;
}

bool WebFrameLoaderClient::canHandleRequest(const ResourceRequest& request) const
{
    WebPage* webPage = m_frame->page();

	if (webPage && webPage->_fCanHandleRequest)
	{
		if (!webPage->_fCanHandleRequest(request))
			return false;
	}

    return true;
}

bool WebFrameLoaderClient::canShowMIMEType(const String& mimeType) const
{
    bool canShow = mimeType.isNull()
        || MIMETypeRegistry::isSupportedImageMIMEType(mimeType)
        || MIMETypeRegistry::isSupportedNonImageMIMEType(mimeType)
        || (WebProcess::singleton().mediaDocuments() && MIMETypeRegistry::isSupportedMediaMIMEType(mimeType));

    return canShow;
}

bool WebFrameLoaderClient::canShowMIMETypeAsHTML(const String& mimeType) const
{
    return MIMETypeRegistry::isSupportedNonImageMIMEType(mimeType);
}

bool WebFrameLoaderClient::representationExistsForURLScheme(WTF::StringView /*URLScheme*/) const
{
    notImplemented();
    return false;
}

String WebFrameLoaderClient::generatedMIMETypeForURLScheme(WTF::StringView /*URLScheme*/) const
{
    notImplemented();
    return String();
}

void WebFrameLoaderClient::frameLoadCompleted()
{
    // Note: Can be called multiple times.
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    if (m_frame->isMainFrame() && !m_didCompletePageTransition) {
        webPage->didCompletePageTransition();
        m_didCompletePageTransition = true;
    }
}

void WebFrameLoaderClient::saveViewStateToItem(HistoryItem& historyItem)
{
}

bool WebFrameLoaderClient::supportsAsyncShouldGoToHistoryItem() const
{
    return false;
}

void WebFrameLoaderClient::restoreViewState()
{
    // Inform the UI process of the scale factor.
  //  double scaleFactor = m_frame->coreFrame()->loader().history().currentItem()->pageScaleFactor();

    // A scale factor of 0 means the history item has the default scale factor, thus we do not need to update it.
//    if (scaleFactor)
//        m_frame->page()->send(Messages::WebPageProxy::PageScaleFactorDidChange(scaleFactor));

	notImplemented();
}

void WebFrameLoaderClient::provisionalLoadStarted()
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

    if (m_frame->isMainFrame()) {
        webPage->didStartPageTransition();
        m_didCompletePageTransition = false;
    }
}

void WebFrameLoaderClient::didFinishLoad()
{
}

void WebFrameLoaderClient::prepareForDataSourceReplacement()
{
    notImplemented();
}

Ref<DocumentLoader> WebFrameLoaderClient::createDocumentLoader(ResourceRequest&& request, SubstituteData&& substituteData)
{
    return m_frame->page()->createDocumentLoader(*m_frame->coreFrame(), WTFMove(request), WTFMove(substituteData));
}

void WebFrameLoaderClient::updateCachedDocumentLoader(WebCore::DocumentLoader& loader)
{
    m_frame->page()->updateCachedDocumentLoader(static_cast<WebDocumentLoader&>(loader), *m_frame->coreFrame());
}

void WebFrameLoaderClient::setTitle(const StringWithDirection& title, const URL& url)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;
	
	// this is not an actual titlebar change it seems
	notImplemented();
}

String WebFrameLoaderClient::userAgent(const URL& url) const
{
    auto* webPage = m_frame->page();
    if (!webPage || !webPage->_fUserAgentForURL)
        return WebCore::standardUserAgent();

    // about:, blob: and data: documents have no site of their own to go by.
    if (url.protocolIsAbout() || url.protocolIsBlob() || url.protocolIsData())
        return webPage->_fUserAgentForURL(String());
    return webPage->_fUserAgentForURL(url.truncatedForUseAsBase().string());
}

String WebFrameLoaderClient::overrideContentSecurityPolicy() const
{
    return String();
}

void WebFrameLoaderClient::savePlatformDataToCachedFrame(CachedFrame* cachedFrame)
{
    WebPage* webPage = m_frame->page();
    if (!webPage)
        return;

//    HasInsecureContent hasInsecureContent;
//    if (webPage->sendSync(Messages::WebPageProxy::HasInsecureContent(), Messages::WebPageProxy::HasInsecureContent::Reply(hasInsecureContent)))
//    cachedFrame->setHasInsecureContent(hasInsecureContent);
}

RefPtr<WebCore::HistoryItem> WebFrameLoaderClient::createHistoryItemTree(bool clipAtTarget, WebCore::BackForwardItemIdentifier itemID) const
{
    auto* coreFrame = m_frame->coreFrame();
    return coreFrame->loader().history().createItemTree(*coreFrame, clipAtTarget, itemID);
}

void WebFrameLoaderClient::transitionToCommittedFromCachedFrame(CachedFrame*)
{
//    const ResourceResponse& response = m_frame->coreFrame()->loader().documentLoader()->response();
    m_frameCameFromPageCache = true;
}

void WebFrameLoaderClient::transitionToCommittedForNewPage(InitializingIframe)
{
    WebPage* webPage = m_frame->page();

    bool isMainFrame = m_frame->isMainFrame();
    bool shouldUseFixedLayout = false;//isMainFrame;// && webPage->useFixedLayout();
    bool shouldDisableScrolling = !isMainFrame; //isMainFrame && !webPage->mainFrameIsScrollable();
    bool shouldHideScrollbars = shouldDisableScrolling || isMainFrame;
    auto psize = webPage->size();
    IntRect fixedVisibleContentRect = webPage->bounds();

    // force rendering tree destruction now... macOS seems to do just that
    auto* coreFrame = m_frame->coreFrame();
    if (isMainFrame && coreFrame->view())
        coreFrame->view()->setParentVisible(false);
    coreFrame->setView(nullptr);

    // const ResourceResponse& response = m_frame->coreFrame()->loader().documentLoader()->response();
    m_frameCameFromPageCache = false;

    ScrollbarMode defaultScrollbarMode = shouldHideScrollbars ? ScrollbarMode::AlwaysOff : ScrollbarMode::Auto;

    ScrollbarMode horizontalScrollbarMode = webPage->alwaysShowsHorizontalScroller() ? ScrollbarMode::AlwaysOn : defaultScrollbarMode;
    ScrollbarMode verticalScrollbarMode = webPage->alwaysShowsVerticalScroller() ? ScrollbarMode::AlwaysOn : defaultScrollbarMode;

    bool horizontalLock = shouldHideScrollbars || webPage->alwaysShowsHorizontalScroller();
    bool verticalLock = shouldHideScrollbars || webPage->alwaysShowsVerticalScroller();

//dprintf("%s: rect size %d %d, fixedl %d mainf %d %d %d vsmode %d\n", __PRETTY_FUNCTION__, fixedVisibleContentRect.width(),
//fixedVisibleContentRect.height(),shouldUseFixedLayout, isMainFrame, horizontalLock, verticalLock, int(verticalScrollbarMode));

    m_frame->coreFrame()->createView(psize, webPage->backgroundColor(),
        psize, shouldUseFixedLayout,
        horizontalScrollbarMode, horizontalLock, verticalScrollbarMode, verticalLock);

if (isMainFrame)
{
//m_frame->coreFrame()->view()->enableAutoSizeMode(true, { psize.width(), psize.height() });
m_frame->coreFrame()->view()->resize(psize.width(), psize.height());
m_frame->coreFrame()->view()->setVisualUpdatesAllowedByClient(true);
//m_frame->coreFrame()->view()->setViewportSizeForCSSViewportUnits(psize);
}
}

bool WebFrameLoaderClient::canCachePage() const
{
    return true;
}

void WebFrameLoaderClient::convertMainResourceLoadToDownload(DocumentLoader *documentLoader, const ResourceRequest& request, const ResourceResponse& response)
{
    m_frame->convertMainResourceLoadToDownload(documentLoader, request, response);
}

RefPtr<LocalFrame> WebFrameLoaderClient::createFrame(const WTF::AtomString& name, HTMLFrameOwnerElement&ownerElement)
{
    auto* webPage = m_frame->page();

    auto subframe = WebFrame::createSubframe(webPage, name, &ownerElement);
    auto* coreSubframe = subframe->coreFrame();
    if (!coreSubframe)
        return nullptr;

    // The creation of the frame may have run arbitrary JavaScript that removed it from the page already.
    if (!coreSubframe->page())
        return nullptr;

    return coreSubframe;
}

ObjectContentType WebFrameLoaderClient::objectContentType(const URL& url, const String& mimeTypeIn)
{
    String mimeType = mimeTypeIn;
    if (mimeType.isEmpty()) {
        String path = url.path().toString();
        auto dotPosition = path.reverseFind('.');
        if (dotPosition == notFound)
            return ObjectContentType::Frame;
        String extension = path.substring(dotPosition + 1).convertToASCIILowercase();

        // Try to guess the MIME type from the extension.
        mimeType = MIMETypeRegistry::mimeTypeForExtension(extension);
    }

    if (MIMETypeRegistry::isSupportedImageMIMEType(mimeType))
        return ObjectContentType::Image;

    if (MIMETypeRegistry::isSupportedNonImageMIMEType(mimeType))
        return ObjectContentType::Frame;

    return ObjectContentType::None;
}

AtomString WebFrameLoaderClient::overrideMediaType() const
{
    notImplemented();
    return WTF::nullAtom();
}

void WebFrameLoaderClient::dispatchDidClearWindowObjectInWorld(DOMWrapperWorld& world)
{
	if (!world.isNormal() || !m_frame->isMainFrame())
		return;
	WebPage* webPage = m_frame->page();
	if (webPage && webPage->_fDidClearMainWindowObject)
		webPage->_fDidClearMainWindowObject();
}

void WebFrameLoaderClient::dispatchGlobalObjectAvailable(DOMWrapperWorld& world)
{
}

void WebFrameLoaderClient::willInjectUserScript(DOMWrapperWorld& world)
{
}

void WebFrameLoaderClient::dispatchWillDisconnectDOMWindowExtensionFromGlobalObject(WebCore::DOMWindowExtension* extension)
{
}

void WebFrameLoaderClient::dispatchDidReconnectDOMWindowExtensionToGlobalObject(WebCore::DOMWindowExtension* extension)
{
}

void WebFrameLoaderClient::dispatchWillDestroyGlobalObjectForDOMWindowExtension(WebCore::DOMWindowExtension* extension)
{
}

void WebFrameLoaderClient::didChangeScrollOffset()
{
}

bool WebFrameLoaderClient::allowScript(bool enabledPerSettings)
{
    if (!enabledPerSettings)
        return false;

	return true;
}

bool WebFrameLoaderClient::shouldForceUniversalAccessFromLocalURL(const URL& url)
{
    if (!m_frame->page() || !url.protocolIsFile())
        return false;
    CString path = url.fileSystemPath().utf8();
    if (LocalAccess::trusted(std::string(path.data(), path.length())))
        return true;
    static bool said;
    if (!said) {
        said = true;
        OSReport("engine: %s keeps the file: origin's limits, only pages under /vol/content or a trusted folder read any origin\n",
            path.data());
    }
    return false;
}

Ref<FrameNetworkingContext> WebFrameLoaderClient::createNetworkingContext()
{
    return WebFrameNetworkingContext::create(m_frame->coreFrame());
}

#if ENABLE(CONTENT_FILTERING)

void WebFrameLoaderClient::contentFilterDidBlockLoad(WebCore::ContentFilterUnblockHandler unblockHandler)
{
    if (!unblockHandler.needsUIProcess()) {
        m_frame->coreFrame()->loader().policyChecker().setContentFilterUnblockHandler(WTFMove(unblockHandler));
        return;
    }

    if (WebPage* webPage { m_frame->page() })
        webPage->send(Messages::WebPageProxy::ContentFilterDidBlockLoadForFrame(unblockHandler, m_frame->frameID()));
}

#endif

void WebFrameLoaderClient::prefetchDNS(const String& hostname)
{
	notImplemented();
//    WebProcess::singleton().prefetchDNS(hostname);
}

void WebFrameLoaderClient::sendH2Ping(const URL& url, CompletionHandler<void(Expected<Seconds, WebCore::ResourceError>&&)>&&completionHandler)
{
	completionHandler(makeUnexpected(WebCore::internalError(url)));
}

void WebFrameLoaderClient::didRestoreScrollPosition()
{
}

// With WEBKIT_BROWSING_LOG set, what becomes of each page's icons goes to the system log.
static bool browsingLog()
{
	static bool enabled = getenv("WEBKIT_BROWSING_LOG");
	return enabled;
}

void WebFrameLoaderClient::getLoadDecisionForIcons(const Vector<std::pair<WebCore::LinkIcon&, uint64_t>>& icons)
{
	WebPage* webPage = m_frame->page();
	auto* documentLoader = m_frame->coreFrame()->loader().documentLoader();
	if (browsingLog())
		OSReport("engine: %u icons for %s\n", static_cast<unsigned>(icons.size()),
			makeString(documentLoader->url().host(), documentLoader->url().path()).utf8().data());

	if (webPage && webPage->_fFavIconLoad && !webPage->_fFavIconLoad(documentLoader->url()))
	{
		if (browsingLog())
			OSReport("engine: icons not wanted\n");
		for (auto& icon : icons)
			documentLoader->didGetLoadDecisionForIcon(false, icon.second, [](FragmentedSharedBuffer*data){});
		return;
	}

	for (auto& icon : icons)
	{
		if (icon.first.type == WebCore::LinkIconType::Favicon)
		{
			if (browsingLog())
				OSReport("engine: loading icon %s\n", makeString(icon.first.url.host(), icon.first.url.path()).utf8().data());
			documentLoader->didGetLoadDecisionForIcon(true, icon.second, [this](FragmentedSharedBuffer*data) {
				finishedLoadingIcon(data);
			});
		}
		else
		{
			documentLoader->didGetLoadDecisionForIcon(false, icon.second, [](FragmentedSharedBuffer*data){});
		}
	}
}

void WebFrameLoaderClient::finishedLoadingIcon(WebCore::FragmentedSharedBuffer* fragmentedData)
{
    if (browsingLog())
        OSReport("engine: icon loaded, %u bytes\n", fragmentedData ? static_cast<unsigned>(fragmentedData->size()) : 0);
    if (!fragmentedData || !fragmentedData->size())
        return;

    WebPage* webPage = m_frame->page();
    if (webPage && webPage->_fFavIconLoaded)
        webPage->_fFavIconLoaded(fragmentedData->makeContiguous(), m_frame->coreFrame()->loader().documentLoader()->url());
}

#if ENABLE(APPLICATION_MANIFEST)
void WebFrameLoaderClient::finishedLoadingApplicationManifest(uint64_t, const std::optional<WebCore::ApplicationManifest>&)
{
	notImplemented();
}
#endif

} // namespace WebKit
