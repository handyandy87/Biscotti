// The painted page's damage: which 64-pixel tiles of the view need painting again, and the move a
// scroll makes of the pixels already there. No WebCore types, so a Mac test builds it alone.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

namespace PageDamage {

inline constexpr int ceilingDivide(const int value, const int divider)
{
	return 1 + ((value - 1) / divider);
}

struct Rect {
	int x { 0 };
	int y { 0 };
	int width { 0 };
	int height { 0 };

	bool isEmpty() const { return width <= 0 || height <= 0; }
	bool operator==(const Rect& other) const
	{
		return x == other.x && y == other.y && width == other.width && height == other.height;
	}
	Rect moved(int dx, int dy) const { return { x + dx, y + dy, width, height }; }
	Rect intersected(const Rect& other) const
	{
		int left = std::max(x, other.x);
		int top = std::max(y, other.y);
		int right = std::min(x + width, other.x + other.width);
		int bottom = std::min(y + height, other.y + other.height);
		if (right <= left || bottom <= top)
			return { };
		return { left, top, right - left, bottom - top };
	}
};

class TiledDamage
{
	static constexpr int m_tileSize = 64;
	static constexpr int m_bitDivider = 32;

	class EncapsulatingRect
	{
	public:

		EncapsulatingRect() = default;
		~EncapsulatingRect() = default;

		inline int x() const { return m_x; }
		inline int y() const { return m_y; }
		inline int width() const { return m_width; }
		inline int height() const { return m_height; }

		inline void encapsulateCoords(int x, int y, int width, int height)
		{
			if (isValid())
			{
				int maxX = std::max(x + width - 1, m_x + m_width - 1);
				m_x = std::min(m_x, x);
				m_width = (maxX - m_x) + 1;
				int maxY = std::max(y + height - 1, m_y + m_height - 1);
				m_y = std::min(m_y, y);
				m_height = (maxY - m_y) + 1;
			}
			else
			{
				m_x = x;
				m_y = y;
				m_width = width;
				m_height = height;
			}
		}
		
		inline void inflateWidthToPoint(int xPlusWidth)
		{
			m_width = xPlusWidth - m_x;
		}

		inline bool isValid() const { return m_width > 0; }

		inline void reset()
		{
			m_width = -1;
		}
		
		inline void clip(const int width, const int height)
		{
			m_width = std::min(m_width, width - m_x);
			m_height = std::min(m_height, height - m_y);
		}

	protected:
		int m_x;
		int m_y;
		int m_width = -1;
		int m_height;
	};

public:

	TiledDamage() = default;
	~TiledDamage() = default;

	inline int width() const { return m_width; }
	inline int height() const { return m_height; }
	inline int rows() const { return m_rows; }
	inline int columns() const { return m_columns; }

	void resize(const int width, const int height)
	{
		if (width != m_width || height != m_height)
		{
			m_width = width;
			m_height = height;
			
			m_rows = ceilingDivide(width, m_tileSize);
			m_columns = ceilingDivide(height, m_tileSize);
			m_cells = m_rows * m_columns;
			
			m_damage.resize(m_cells);
			for (int i = 0; i < m_cells; i++)
				m_damage[i] = true;
			
			m_damageRect.reset();
			m_damageRect.encapsulateCoords(0, 0, m_rows, m_columns);
		}
	}

	void invalidate()
	{
		for (int i = 0; i < m_cells; i++)
			m_damage[i] = true;
		m_damageRect.reset();
		m_damageRect.encapsulateCoords(0, 0, m_rows, m_columns);
	}
	
	void invalidate(int x, int y, int width, int height)
	{
		if (x < 0)
		{
			width += x;
			x = 0;
		}
		
		if (y < 0)
		{
			height += y;
			y = 0;
		}

		if (x + width > m_width)
			width = m_width - x;
		if (y + height > m_height)
			height = m_height - y;

		if (width < 0 || height < 0)
			return;

		// switch to tile bits from units...
		int maxX = ceilingDivide(x + width, m_tileSize);
		int maxY = ceilingDivide(y + height, m_tileSize);
		x /= m_tileSize;
		y /= m_tileSize;
		width = maxX - x;
		height = maxY - y;

		// so now x and y are row and column numbers...
		m_damageRect.encapsulateCoords(x, y, width, height);
		
		// damage the tiles...
		int bitIndex = x + (y * m_rows);
		for (int i = 0; i < height; i++)
		{
			for (int j = 0; j < width; j++)
				m_damage[bitIndex + j] = true;
			bitIndex += m_rows;
		}
	}
	
	void visitDamagedTiles(std::function<void(const int x, const int y, const int width, const int height)> &&visitor)
	{
		EncapsulatingRect lastRect;
		EncapsulatingRect rect;

		for (int y = m_damageRect.y(); y < m_damageRect.y() + m_damageRect.height(); y++)
		{
			for (int x = m_damageRect.x(); x < m_damageRect.x() + m_damageRect.width(); x++)
			{
				if (m_damage[(y * m_rows) + x])
				{
					if (rect.isValid())
					{
						rect.inflateWidthToPoint(((x + 1) * m_tileSize));
					}
					else
					{
						rect.encapsulateCoords(x * m_tileSize, y * m_tileSize, m_tileSize, m_tileSize);
					}
				}
				else if (rect.isValid())
				{
					rect.clip(m_width, m_height);
					visitor(rect.x(), rect.y(), rect.width(), rect.height());
					rect.reset();
				}
			}
			
			if (rect.isValid())
			{
				if (!lastRect.isValid() || (lastRect.x() == rect.x() && lastRect.width() == rect.width()
					&& lastRect.y() + lastRect.height() == rect.y()))
				{
					lastRect.encapsulateCoords(rect.x(), rect.y(), rect.width(), rect.height());
				}
				else if (lastRect.isValid())
				{
					lastRect.clip(m_width, m_height);
					visitor(lastRect.x(), lastRect.y(), lastRect.width(), lastRect.height());
					lastRect.reset();
					lastRect.encapsulateCoords(rect.x(), rect.y(), rect.width(), rect.height());
				}
				
				rect.reset();
			}
		}

		if (lastRect.isValid())
		{
			lastRect.clip(m_width, m_height);
			visitor(lastRect.x(), lastRect.y(), lastRect.width(), lastRect.height());
		}
	}
	
	// After the pixels inside the area moved by dx, dy: damage inside it goes along too, since the
	// pixels that moved onto it are as stale as the ones that were there. The damage it had stays.
	void move(int dx, int dy, int areaX, int areaY, int areaWidth, int areaHeight)
	{
		std::vector<Rect> moved;
		Rect area { areaX, areaY, areaWidth, areaHeight };
		visitDamagedTiles([&](const int x, const int y, const int width, const int height) {
			Rect rect = Rect { x, y, width, height }.intersected(area).moved(dx, dy).intersected(area);
			if (!rect.isEmpty())
				moved.push_back(rect);
		});
		for (auto& rect : moved)
			invalidate(rect.x, rect.y, rect.width, rect.height);
	}

	void clear()
	{
		m_damageRect.reset();
		for (int i = 0; i < m_cells; i++)
			m_damage[i] = false;
	}
	
	bool hasDamage() const { return m_damageRect.isValid(); }

protected:
	std::vector<bool> m_damage;
	EncapsulatingRect m_damageRect;
	int m_width = 0;
	int m_height = 0;
	int m_rows = 0;
	int m_columns = 0;
	int m_cells = 0;
};

// A scroll's move of the view's pixels, put off until the next paint, so it happens while the
// app has the page locked. The damage moves when the scroll comes in, so damage from before it
// and after it both end up where the pixels will be. Moves of the same area add up. A move of
// another area, or one as big as the area, paints the whole view instead.
class Scroll {
public:
	// What's inside area, in view pixels, moved by dx, dy.
	void scroll(TiledDamage& damage, int dx, int dy, Rect area)
	{
		area = area.intersected({ 0, 0, damage.width(), damage.height() });
		if (area.isEmpty() || (!dx && !dy))
			return;
		if (m_pending && !(area == m_area)) {
			reset();
			damage.invalidate();
			return;
		}
		int totalX = m_dx + dx;
		int totalY = m_dy + dy;
		if (std::abs(totalX) >= area.width || std::abs(totalY) >= area.height) {
			reset();
			damage.invalidate();
			return;
		}
		m_pending = true;
		m_area = area;
		m_dx = totalX;
		m_dy = totalY;
		damage.move(dx, dy, area.x, area.y, area.width, area.height);
		// What the move uncovered: a band dx wide on the side it moved away from, and dy tall.
		if (dx > 0)
			damage.invalidate(area.x, area.y, dx, area.height);
		else if (dx < 0)
			damage.invalidate(area.x + area.width + dx, area.y, -dx, area.height);
		if (dy > 0)
			damage.invalidate(area.x, area.y, area.width, dy);
		else if (dy < 0)
			damage.invalidate(area.x, area.y + area.height + dy, area.width, -dy);
	}

	bool pending() const { return m_pending; }

	// Before the damage gets painted: moves the pixels, 4 bytes each and stride bytes a row, by
	// every scroll since the last call. Gives the area that moved, which the screen needs whole, or
	// an empty one.
	Rect apply(uint8_t* pixels, int stride)
	{
		if (!m_pending)
			return { };
		Rect area = m_area;
		int dx = m_dx;
		int dy = m_dy;
		reset();
		int rows = area.height - std::abs(dy);
		size_t bytes = static_cast<size_t>(area.width - std::abs(dx)) * 4;
		int toX = area.x + std::max(dx, 0);
		int fromX = toX - dx;
		// Rows go in the order that never reads one already written.
		for (int i = 0; i < rows; i++) {
			int toY = dy > 0 ? area.y + area.height - 1 - i : area.y + i;
			int fromY = toY - dy;
			memmove(pixels + static_cast<size_t>(toY) * stride + static_cast<size_t>(toX) * 4,
				pixels + static_cast<size_t>(fromY) * stride + static_cast<size_t>(fromX) * 4, bytes);
		}
		return area;
	}

	// Forgets a move that waits, when the view's pixels go or change size.
	void reset()
	{
		m_pending = false;
		m_area = { };
		m_dx = 0;
		m_dy = 0;
	}

private:
	bool m_pending { false };
	Rect m_area;
	int m_dx { 0 };
	int m_dy { 0 };
};

} // namespace PageDamage
