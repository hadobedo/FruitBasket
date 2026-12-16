#include <cstdio>
#include <yoga/Yoga.h>
int main() {
  YGNodeRef r = YGNodeNew();
  YGNodeStyleSetWidth(r, 256);
  YGNodeStyleSetHeight(r, 256);
  YGNodeStyleSetFlexDirection(r, YGFlexDirectionColumn);
  for (int i = 0; i < 3; i++) {
    YGNodeRef c = YGNodeNew();
    YGNodeStyleSetFlexGrow(c, 1);
    YGNodeStyleSetMargin(c, YGEdgeAll, 4);
    YGNodeInsertChild(r, c, i);
  }
  YGNodeCalculateLayout(r, YGUndefined, YGUndefined, YGDirectionLTR);
  for (int i = 0; i < 3; i++) {
    auto c = YGNodeGetChild(r, i);
    std::printf("%g %g %g %g\n", YGNodeLayoutGetLeft(c), YGNodeLayoutGetTop(c),
                YGNodeLayoutGetWidth(c), YGNodeLayoutGetHeight(c));
  }
  YGNodeFreeRecursive(r);
}
