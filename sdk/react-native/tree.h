#pragma once
#include "paint.h"
#ifdef RN_THUMBNAILS
#include "thumbnail.h"
#endif
#ifdef RN_ICONS
#include "icons.h"
#endif
#include <stdexcept>
#include <yoga/Yoga.h>

struct Style {
  jsi::Runtime &rt;
  jsi::Object obj;
  std::string str(const char *key, const char *fallback = "") const {
    auto v = obj.getProperty(rt, key);
    return v.isString() ? v.asString(rt).utf8(rt) : fallback;
  }
  float num(const char *key, float fallback = YGUndefined) const {
    auto v = obj.getProperty(rt, key);
    if (!v.isNumber() || !std::isfinite(v.asNumber()))
      return fallback;
    return std::clamp(v.asNumber(), -4096., 4096.);
  }
  int color(const char *key, int fallback) const {
    auto s = str(key);
    return s.size() == 7 && s[0] == '#'
               ? int(strtoul(s.c_str() + 1, nullptr, 16))
               : fallback;
  }
};

struct Node {
  YGNodeRef yoga = YGNodeNew();
  std::vector<std::unique_ptr<Node>> children;
  int bg = -1, color = 0xffffff, radius = 0;
  bool scroll = false, clip = false;
  int icon = -1, tag = 0;
#ifdef RN_THUMBNAILS
  int thumbnail = -1;
  std::string resizeMode;
#endif
  std::unique_ptr<jsi::Function> onLayout;
  void report(jsi::Runtime &rt, const jsi::Function &event, double px = 0, double py = 0) {
    double x = YGNodeLayoutGetLeft(yoga), y = YGNodeLayoutGetTop(yoga);
    if (tag)
      event.call(rt, tag, x, y, double(YGNodeLayoutGetWidth(yoga)),
                 double(YGNodeLayoutGetHeight(yoga)), px+x, py+y,
                 onLayout ? jsi::Value(rt,*onLayout) : jsi::Value::undefined());
    for (auto &child : children)
      child->report(rt, event, px+x, py+y);
  }
  Font font;
  int maxLines = 0, opacity = 255;
  std::vector<std::string> lines(int width) const {
    auto result = font.lines(text, width);
    if (maxLines > 0 && result.size() > size_t(maxLines)) {
      result.resize(maxLines);
      auto &last = result.back();
      while (!last.empty() && font.width(last + "...") > width)
        last.pop_back();
      last += "...";
    }
    return result;
  }
  std::string text, align;
  ~Node() { YGNodeFree(yoga); }
  void append(std::unique_ptr<Node> child) {
    YGNodeInsertChild(yoga, child->yoga, children.size());
    children.push_back(std::move(child));
  }
  static YGSize measure(YGNodeConstRef y, float w, YGMeasureMode mode, float,
                        YGMeasureMode) {
    auto &n = *static_cast<Node *>(YGNodeGetContext(y));
    auto lines =
        n.lines(mode == YGMeasureModeUndefined ? 100000 : int(w));
    int width = 0;
    for (auto &line : lines)
      width = std::max(width, n.font.width(line));
    return {float(width), float(n.font.height * lines.size())};
  }
  void style(const Style &s) {
    opacity = std::lround(255 * std::clamp(s.num("opacity", 1), 0.f, 1.f));
    icon = s.num("icon", -1);
#ifdef RN_THUMBNAILS
    thumbnail = s.num("thumbnail", -1);
    resizeMode = s.str("resizeMode", "contain");
#endif
    bg = s.color("backgroundColor", -1);
    color = s.color("color", 0xffffff);
    radius = s.num("borderRadius", 0);
    clip = scroll || s.str("overflow") == "hidden";
    if (scroll)
      YGNodeStyleSetOverflow(yoga, YGOverflowScroll);
    auto dim = [&](const char *name, auto set, auto percent) {
      auto v = s.str(name);
      if (!v.empty() && v.back() == '%') {
        float p = strtof(v.c_str(), nullptr);
        if (std::isfinite(p))
          percent(yoga, std::clamp(p, 0.f, 1000.f));
      } else if (auto n = s.num(name); std::isfinite(n))
        set(yoga, n);
    };
    dim("width", YGNodeStyleSetWidth, YGNodeStyleSetWidthPercent);
    dim("height", YGNodeStyleSetHeight, YGNodeStyleSetHeightPercent);
    dim("minWidth", YGNodeStyleSetMinWidth, YGNodeStyleSetMinWidthPercent);
    dim("minHeight", YGNodeStyleSetMinHeight, YGNodeStyleSetMinHeightPercent);
    dim("maxWidth", YGNodeStyleSetMaxWidth, YGNodeStyleSetMaxWidthPercent);
    dim("maxHeight", YGNodeStyleSetMaxHeight, YGNodeStyleSetMaxHeightPercent);
    if (s.str("flexDirection") == "row")
      YGNodeStyleSetFlexDirection(yoga, YGFlexDirectionRow);
    if (s.str("flexWrap") == "wrap")
      YGNodeStyleSetFlexWrap(yoga, YGWrapWrap);
    if (s.str("position") == "absolute")
      YGNodeStyleSetPositionType(yoga, YGPositionTypeAbsolute);
    if (auto inset = s.num("inset"); std::isfinite(inset))
      YGNodeStyleSetPosition(yoga, YGEdgeAll, inset);
    if (s.str("alignSelf") == "center")
      YGNodeStyleSetAlignSelf(yoga, YGAlignCenter);
    for (auto [key, edge] : {std::pair{"left", YGEdgeLeft},
                             {"top", YGEdgeTop},
                             {"right", YGEdgeRight},
                             {"bottom", YGEdgeBottom}})
      if (auto n = s.num(key); std::isfinite(n))
        YGNodeStyleSetPosition(yoga, edge, n);
    for (auto [key, edge] : {std::pair{"", YGEdgeAll},
                             {"Horizontal", YGEdgeHorizontal},
                             {"Vertical", YGEdgeVertical},
                             {"Left", YGEdgeLeft},
                             {"Top", YGEdgeTop},
                             {"Right", YGEdgeRight},
                             {"Bottom", YGEdgeBottom}}) {
      if (auto n = s.num((std::string("padding") + key).c_str());
          std::isfinite(n))
        YGNodeStyleSetPadding(yoga, edge, n);
      if (auto n = s.num((std::string("margin") + key).c_str());
          std::isfinite(n))
        YGNodeStyleSetMargin(yoga, edge, n);
    }
    YGNodeStyleSetGap(yoga, YGGutterAll, s.num("gap", 0));
    YGNodeStyleSetFlex(yoga, s.num("flex"));
    YGNodeStyleSetFlexGrow(yoga, s.num("flexGrow"));
    YGNodeStyleSetFlexShrink(yoga, s.num("flexShrink"));
    auto a = s.str("alignItems"), j = s.str("justifyContent");
    if (a == "center")
      YGNodeStyleSetAlignItems(yoga, YGAlignCenter);
    if (a == "flex-start")
      YGNodeStyleSetAlignItems(yoga, YGAlignFlexStart);
    if (a == "flex-end")
      YGNodeStyleSetAlignItems(yoga, YGAlignFlexEnd);
    if (j == "center")
      YGNodeStyleSetJustifyContent(yoga, YGJustifyCenter);
    if (j == "flex-end")
      YGNodeStyleSetJustifyContent(yoga, YGJustifyFlexEnd);
    if (j == "space-between")
      YGNodeStyleSetJustifyContent(yoga, YGJustifySpaceBetween);
    if (j == "space-around")
      YGNodeStyleSetJustifyContent(yoga, YGJustifySpaceAround);
    maxLines = s.num("numberOfLines", 0);
    font.size = std::clamp(int(s.num("fontSize", 14)), 10, 28);
    font.bold = s.str("fontWeight") == "bold" || s.num("fontWeight", 0) >= 600;
    font.height = std::max(1, int(s.num("lineHeight", font.size + 4)));
    align = s.str("textAlign");
  }
  void build(jsi::Runtime &rt, const jsi::Object &obj, int depth, int &left) {
    if (depth > 32 || --left < 0)
      throw std::runtime_error("Canvas tree too large");
    auto name = obj.getProperty(rt, "name").asString(rt).utf8(rt);
    scroll = name == "RCTScrollView";
    bool label = name == "RCTText";
    if (!label && !scroll && name != "RCTView")
      throw std::runtime_error("Unsupported canvas component");
    auto props = obj.getPropertyAsObject(rt, "props");
    style({rt, props.getPropertyAsObject(rt, "style")});
    tag = obj.getProperty(rt, "tag").asNumber();
    auto callback = props.getProperty(rt, "onLayout");
    if (callback.isObject() && callback.asObject(rt).isFunction(rt)) {
      onLayout = std::make_unique<jsi::Function>(callback.asObject(rt).asFunction(rt));
    }
    auto list = obj.getPropertyAsObject(rt, "children").asArray(rt);
    for (size_t i = 0; i < list.size(rt); i++) {
      auto child = list.getValueAtIndex(rt, i).asObject(rt);
      if (label) {
        auto kind = child.getProperty(rt, "name").asString(rt).utf8(rt);
        if (kind == "RCTText") {
          Node span;
          span.build(rt, child, depth + 1, left);
          text += span.text;
        } else if (kind == "RCTRawText") {
          text += child.getPropertyAsObject(rt, "props")
                      .getProperty(rt, "text").asString(rt).utf8(rt);
        } else {
          throw std::runtime_error("Unsupported inline component");
        }
        if (text.size() > 4096)
          throw std::runtime_error("Text too long");
      } else {
        auto node = std::make_unique<Node>();
        node->build(rt, child, depth + 1, left);
        append(std::move(node));
      }
    }
    if (label) {
      YGNodeSetContext(yoga, this);
      YGNodeSetMeasureFunc(yoga, measure);
    }
  }
  void paint(int x, int y, Box viewport, int &offset) {
    x += int(YGNodeLayoutGetLeft(yoga)) * scale;
    y += int(YGNodeLayoutGetTop(yoga)) * scale;
    int w = int(YGNodeLayoutGetWidth(yoga)) * scale, h = int(YGNodeLayoutGetHeight(yoga)) * scale;
    Box box{x, y, x + w, y + h};
    if (!opacity) return;
    if (clip)
      viewport = intersect(box, viewport);
    if (viewport.x >= viewport.r || viewport.y >= viewport.b)
      return;
    // Save the backing pixels only when children need group compositing.
    const int corner = clip ? std::clamp(radius * scale, 0, std::min(w,h)/2) : 0;
    std::vector<unsigned> under;
    if (opacity != 255 || (corner && !children.empty())) {
      under.reserve((viewport.r-viewport.x)*(viewport.b-viewport.y));
      for (int j=viewport.y;j<viewport.b;++j)
        under.insert(under.end(), pixels[j]+viewport.x, pixels[j]+viewport.r);
    }
    if (bg >= 0) rect(box, viewport, radius * scale, bg);
#ifdef RN_THUMBNAILS
    if (thumbnail >= 0 && size_t(thumbnail) < std::size(thumbnails))
      thumbnails[thumbnail].paint(box, viewport, resizeMode);
#endif
#ifdef RN_ICONS
    if (icon >= 0 && size_t(icon) < std::size(icons) && w && h) {
      auto area = intersect(box, viewport);
      for (int j = area.y; j < area.b; ++j)
        for (int i = area.x; i < area.r; ++i) {
          int u = (2 * (i - x) + 1) * 12 / w;
          int v = (2 * (j - y) + 1) * 12 / h;
          blend(pixels[j][i], color, icons[icon][v * 24 + u]);
        }
    }
#endif
    if (!text.empty()) {
      int l = YGNodeLayoutGetPadding(yoga, YGEdgeLeft);
      int width = w / scale - l - YGNodeLayoutGetPadding(yoga, YGEdgeRight);
      int top = y + scale * int(YGNodeLayoutGetPadding(yoga, YGEdgeTop));
      for (auto &line : lines(width)) {
        int extra = width * scale - font.advance(line);
        font.draw(x + l * scale +
                      (align == "center"  ? extra / 2
                       : align == "right" ? extra
                                          : 0),
                  top, line, intersect(viewport, box), color);
        top += font.height * scale;
      }
    }
    int content = 0;
    if (scroll) {
      for (auto &c : children)
        content = std::max(content, int(YGNodeLayoutGetTop(c->yoga) +
                                        YGNodeLayoutGetHeight(c->yoga)));
      offset = std::clamp(offset, 0, std::max(0, content - h / scale));
    }
    for (auto &c : children)
      c->paint(x, y - (scroll ? offset * scale : 0), viewport, offset);
    if (scroll && content * scale > h) {
      int length = std::max(6 * scale, h * h / (content * scale)),
          start = y + (h - length) * offset / (content - h / scale);
      rect({x + w - 3 * scale, start, x + w, start + length}, viewport, scale, 0x8299bc);
    }
    if (!under.empty()) {
      size_t k=0;
      for (int j=viewport.y;j<viewport.b;++j)
        for (int i=viewport.x;i<viewport.r;++i) {
          auto &dst=pixels[j][i];
          if (!insideRound(box,corner,i,j)) dst=under[k];
          else if (opacity!=255) blend(dst,under[k],255-opacity);
          ++k;
        }
    }
  }
};

// A layout callback may update the next frame. Bound feedback loops even if
// an application alternately enlarges and shrinks the same control.
static std::unique_ptr<Node> layoutFrame(jsi::Runtime &rt, jsi::Array list) {
  auto event = rt.global().getPropertyAsFunction(rt, "layoutEvent");
  auto finish = rt.global().getPropertyAsFunction(rt, "finishLayout");
  for (int pass = 0; pass < 8; ++pass) {
    auto root = std::make_unique<Node>();
    int left = 512;
    for (size_t i = 0; i < list.size(rt); i++) {
      auto node = std::make_unique<Node>();
      node->build(rt, list.getValueAtIndex(rt, i).asObject(rt), 0, left);
      root->append(std::move(node));
    }
    YGNodeCalculateLayout(root->yoga, 256, HEIGHT, YGDirectionLTR);
    root->report(rt, event);
    auto next = finish.call(rt);
    if (next.isNull()) return root;
    list = next.asObject(rt).asArray(rt);
  }
  throw std::runtime_error("Layout did not stabilize");
}
