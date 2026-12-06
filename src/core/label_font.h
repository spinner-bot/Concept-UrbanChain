// ============================================================================
// [L1] 文件：core/label_font.h
// 模块：core · 业务数据模型
// 职责：定义地图文字（站名、背景注记）的字体设置 LabelFont。
// 关系：Station、BackgroundFeature、ScenePrimitive 都保存 LabelFont；
//       v5 读写 JSON 时也复用它。
// 关键概念：
//   - family 是字体族；为空表示使用渲染器的默认字体；
//   - sizePx 是字号（像素）；weight 是字重（如 400/700）；
//   - empty() 用于判断是否完全未设置，序列化时可以省略。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string；字体族名称使用。
#include <string>

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] LabelFont：文字字体设置（值类型 struct）。
// 成员：
//   family 字体族，例如 "serif" 或中文字体名；
//   sizePx 字号（像素）；
//   weight 字重（100–900，0 表示未设置）。
// 说明：成员公开，便于 JSON 读写；作为值类型随对象一起拷贝。
// ---------------------------------------------------------------------------
struct LabelFont {
    std::string family;
    int sizePx = 0;
    int weight = 0;

    // [L3] empty：判断是否三项都未设置。
    // [L4] 这是 const 成员函数：不修改对象，const LabelFont 也能调用。
    // [L4] && 表示“三个条件同时成立”；family.empty() 判断字符串为空。
    bool empty() const { return family.empty() && sizePx == 0 && weight == 0; }
};

// [L5] 本文件小结：三项全为默认值即 empty；渲染器遇到空字体时使用全局默认字体。

}  // namespace uc
