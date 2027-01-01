#ifndef S3DASH_LAYOUT_H
#define S3DASH_LAYOUT_H

// Minimal flexbox-like layout for the dash views: a container rect is
// distributed along one axis among items that have a fixed basis
// (grow == 0) or a grow factor sharing the leftover space. Cross-axis
// size is the container's, inset by padding. Pure arithmetic, no
// allocation, host-testable -- views declare WHAT the layout is and
// this computes WHERE it goes, replacing hand-tuned coordinate math.

struct Rect {
    int x, y, w, h;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
};

inline Rect rect_inset(Rect r, int pad)
{
    return { r.x + pad, r.y + pad, r.w - 2 * pad, r.h - 2 * pad };
}

// Vertical slice of r starting at its top, `height` tall.
inline Rect rect_top(Rect r, int height)
{
    return { r.x, r.y, r.w, height };
}

// What remains of r below a top slice of `height` (plus `gap`).
inline Rect rect_below(Rect r, int height, int gap = 0)
{
    return { r.x, r.y + height + gap, r.w, r.h - height - gap };
}

enum class FlexDir { Row, Column };

struct FlexItem {
    int basis; // main-axis size used when grow == 0
    int grow;  // share of leftover main-axis space; 0 = fixed at basis
};

// Distribute `container` (after padding) along `dir` with `gap` px
// between items. Fixed items take their basis; the remaining space is
// split among grow items in proportion to grow (integer division
// leftovers go to the last grow item). Writes `count` rects to `out`.
// Cross-axis: every item spans the full padded cross size.
inline void flex_layout(Rect container, FlexDir dir, int padding, int gap,
                        const FlexItem *items, int count, Rect *out)
{
    Rect inner = rect_inset(container, padding);
    int mainAvail = (dir == FlexDir::Row ? inner.w : inner.h) - gap * (count > 0 ? count - 1 : 0);
    int fixed = 0, growTotal = 0, lastGrow = -1;
    for (int i = 0; i < count; i++) {
        if (items[i].grow > 0) {
            growTotal += items[i].grow;
            lastGrow = i;
        } else {
            fixed += items[i].basis;
        }
    }
    int leftover = mainAvail - fixed;
    if (leftover < 0)
        leftover = 0;
    int pos = (dir == FlexDir::Row ? inner.x : inner.y);
    for (int i = 0; i < count; i++) {
        int main;
        if (items[i].grow > 0) {
            main = (i == lastGrow) ? leftover : (int)((long)leftover * items[i].grow / growTotal);
            leftover -= main;
        } else {
            main = items[i].basis;
        }
        if (dir == FlexDir::Row)
            out[i] = { pos, inner.y, main, inner.h };
        else
            out[i] = { inner.x, pos, inner.w, main };
        pos += main + gap;
    }
}

#endif
