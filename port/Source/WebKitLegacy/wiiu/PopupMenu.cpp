#include "PopupMenu.h"
#include "WebPage.h"
#include <WebCore/IntRect.h>
#include <WebCore/LocalFrameView.h>
#include <wtf/text/AtomString.h>


using namespace WebCore;
using namespace WTF;

namespace WebKit {

PopupMenuMorphOS::PopupMenuMorphOS(WebCore::PopupMenuClient* client, WebPage* page)
	: m_page(page)
	, m_client(client)
{

}

PopupMenuMorphOS::~PopupMenuMorphOS()
{

}

void PopupMenuMorphOS::show(const WebCore::IntRect& rect, WebCore::LocalFrameView& view, int)
{
	if (!m_client || !m_page->_fPopup)
	{
		hide();
		return;
	}

	m_open = this;
	IntRect rViewCoords(view.contentsToWindow(rect.location()), rect.size());
	m_page->_fPopup(*this, rViewCoords);
}

void PopupMenuMorphOS::choose(int index)
{
	RefPtr<PopupMenu> protectedThis = WTFMove(m_open);
	if (!protectedThis || !m_client)
		return;
	m_client->popupDidHide();
	if (index >= 0 && m_client)
		m_client->valueChanged(index);
}

void PopupMenuMorphOS::hide()
{
	RefPtr<PopupMenu> protectedThis = WTFMove(m_open);
	if (m_client)
		m_client->popupDidHide();
	if (protectedThis && m_page->_fPopupClosed)
		m_page->_fPopupClosed(*this);
}

void PopupMenuMorphOS::updateFromElement()
{

}

void PopupMenuMorphOS::disconnectClient()
{
	m_client = nullptr;
	RefPtr<PopupMenu> protectedThis = WTFMove(m_open);
	if (protectedThis && m_page->_fPopupClosed)
		m_page->_fPopupClosed(*this);
}

SearchPopupMenuMorphOS::SearchPopupMenuMorphOS(PopupMenuClient* client, WebPage* page)
    : m_popup(adoptRef(*new PopupMenuMorphOS(client, page)))
{
}

PopupMenu* SearchPopupMenuMorphOS::popupMenu()
{
    return m_popup.ptr();
}

void SearchPopupMenuMorphOS::saveRecentSearches(const AtomString&, const Vector<RecentSearch>& /*searchItems*/)
{
}

void SearchPopupMenuMorphOS::loadRecentSearches(const AtomString&, Vector<RecentSearch>& /*searchItems*/)
{
}

bool SearchPopupMenuMorphOS::enabled()
{
    return false;
}
	
}
