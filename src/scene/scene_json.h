// ============================================================================
// [L1] 文件：scene/scene_json.h
// 模块：scene · 平台无关渲染场景
// 职责：声明 SceneSnapshot -> v5 前端协议 JSON 字符串的序列化入口。
// 关系：输入来自 scene_builder 的快照，输出交给 Web 前端；不依赖任何 JSON 库，
//       手写序列化以保证输出字段与协议完全可控。
// 关键概念：
//   - 输出是紧凑 JSON（无多余空白），字段顺序固定；
//   - 可选字段（points/center/text/style 细节/semantic）按需输出，减少体积；
//   - 颜色统一转成 "#rrggbb" 字符串，坐标是数值。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string，作为序列化返回值。
#include <string>

// [L4] SceneSnapshot 的定义；序列化只读它，不修改。
#include "scene/scene_types.h"

// [L4] namespace uc + scene：与场景子模块一致。
namespace uc {
namespace scene {

// [L3] sceneToJson：把虚拟画布快照序列化成 JSON 文本。
// 参数：snapshot 只读快照（const 引用，不复制）。
// 返回：紧凑 JSON 字符串，含 version/bounds/layers/primitives。
// 副作用：无；纯函数，同一输入总得到同一输出。
// 复杂度：O(图元数 + 总点数)。
// 调用方：Web 前端协议输出、调试/测试。
// 将虚拟画布序列化为 v5 前端协议 JSON。
std::string sceneToJson(const SceneSnapshot& snapshot);

// [L5] 本文件小结：对外只暴露一个纯函数；所有转义、颜色格式、可选字段逻辑
// 都封装在 scene_json.cpp 的匿名 namespace 中。

}  // namespace scene
}  // namespace uc
