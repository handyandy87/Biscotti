#pragma once
#include "WebKit.h"
#include <WebCore/PopupMenu.h>
#include <WebCore/PopupMenuClient.h>
#include <WebCore/SearchPopupMenu.h>

namespace WebCore {
	class PopupMenuClient;
}

namespace WebKit {

class WebPage;

class PopupMenuMorphOS : public WebCore::PopupMenu
{
public:
    PopupMenuMorphOS(WebCore::PopupMenuClient* client, WebPage* page);
    ~PopupMenuMorphOS();

    void show(const WebCore::IntRect&, WebCore::LocalFrameView&, int index) override;
    void hide() override;
    void updateFromElement() override;
    void disconnectClient() override;

    // While the list is open: what it holds, for the embedding to draw, and the embedding's answer,
    // an index into the client's items or -1 for none. The list stays open until it's answered or the
    // page closes it.
    WebCore::PopupMenuClient* client() const { return m_client; }
    void choose(int index);

private:
	WebKit::WebPage*          m_page;
	WebCore::PopupMenuClient* m_client;
	// Holds the list while it's open, since the page may drop it first.
	RefPtr<PopupMenuMorphOS>  m_open;
};

class SearchPopupMenuMorphOS : public WebCore::SearchPopupMenu {
public:
    SearchPopupMenuMorphOS(WebCore::PopupMenuClient*, WebPage* page);

    WebCore::PopupMenu* popupMenu() override;
    void saveRecentSearches(const AtomString& name, const Vector<WebCore::RecentSearch>&) override;
    void loadRecentSearches(const AtomString& name, Vector<WebCore::RecentSearch>&) override;
    bool enabled() override;

private:
    Ref<PopupMenuMorphOS> m_popup;
};

};
