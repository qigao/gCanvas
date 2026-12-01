# 图像 Shader / Material 运行时

本增量把普通矩形图像和自定义矩形图像效果接入同一套运行路径，推进
[#82](https://github.com/qigao/stun/issues/82)、[#83](https://github.com/qigao/stun/issues/83)、
[#84](https://github.com/qigao/stun/issues/84)、[#85](https://github.com/qigao/stun/issues/85) 和
[#414](https://github.com/qigao/stun/issues/414)。默认图像 shader 与颜色矩阵 shader 都来自
真实 Slang 编译产物，使用同一个资源注册表、参数打包、程序缓存和绘制队列。

## 启用与依赖

Windows x64 LLVM-MinGW 使用仓库根目录的 `shader-mingw` 预设。
使用 `shader-vulkan-mingw` 运行 Vulkan 像素测试。
[Slate 构建和测试](../README.md#windows-shader-build)

在现有构建中显式启用：

```cmake
set(GCANVAS_BUILD_SHADER_MODEL ON)
set(GCANVAS_BUILD_SHADER_RUNTIME ON)
```

两个选项均默认关闭。运行时目标是 `gCanvas::ShaderRuntime`；开启时，所选 OpenGL、
OpenGLES、Vulkan 后端公开链接该目标。`gCanvas::Core` 只增加受编译定义保护的前置声明
和 Context 虚接口，不链接 CMeta、JSON、SHA 或编译器库。`ShaderRuntime` 链接 Core 和
ShaderModel，JSON 与 PicoSHA2 仅为其私有实现依赖。启用运行时的安装包需要 CMeta；
仅启用 ShaderModel 的安装包仍按显式组件加载 CMeta。

应用执行时不需要 Slang、SPIRV-Cross、SPIRV-Tools、Python 或文件系统。它们属于离线
构建工具。内建资产以生成的 C++ 数据纳入源代码，Android 也直接使用同一份目标字节。
现有 Android 生命周期 APK 使用发布的 CMeta/Salts Android x64 SDK，测试最低 API 为 26；
它没有携带宿主端库或编译器。

## 应用接口

以下函数可直接放入使用 gCanvas 的应用中；传入该 Context 已拥有的 Image：

```cpp
#include <gcanvas/context.hpp>
#include <gcanvas/shader_assets.hpp>

void draw_color_effect(gcanvas::Context& canvas, gcanvas::Image& image)
{
    auto& shader = canvas.create_shader(gcanvas::shader::color_matrix_asset());
    auto& material = canvas.create_material(shader);
    gcanvas::generated::ColorMatrixParams parameters{};
    parameters.bias[0] = 0.1f;
    material.set_parameters(*gcanvas::generated::ColorMatrixParams_data(),
                            &parameters, sizeof(parameters));
    canvas.draw_image(10.0f, 20.0f, 120.0f, 80.0f, image, material);
}
```

实际应用应在初始化时创建 Shader/Material，并在各帧复用它们。示例函数表达完整的创建、
写入、入队关系，不应每帧重复创建资源。

自定义资产通过 `ShaderAsset::from_memory(manifest, {spirv, glsl410, essl300})` 加载。
参数均为字节视图；构造成功后资产拥有不可变副本，输入内存可释放。调用前应从离线编译器
发布的一份 manifest 快照取得三个对应 payload，不能混用不同 generation。加载会检查
完整模型、版本、色彩/alpha/UV/coverage 契约、payload 长度/SHA256、SPIR-V 基本边界和
provenance 的 build key。GPU 程序在 Context 创建 Shader 时才实现。

`Material` 只保存参数。唯一的采样图像来自 `draw_image` 的 Image 参数，不存在第二个
可以独立改变的图像绑定状态。带源区域的重载接受源图像像素坐标，随后按图像尺寸生成
归一化 UV；末尾的 `Transform` 使用现有 gCanvas 几何变换语义。

## 状态归属与生命周期

| 状态 | 所有者及可变性 | 生效时刻 |
| --- | --- | --- |
| ShaderAsset | 共享的不可变数据；不依赖 Context | 完整校验通过后 |
| Shader | Context 拥有；固定资产和目标绑定计划 | GPU 实现成功后注册 |
| Material | Context 拥有；使用 CMeta 原子校验并写入整条参数记录 | `set_parameters` 成功后 |
| 绘制命令 | Context 拥有；包含参数字节快照和图像身份 | `draw_image` 入队时 |
| 原生程序/管线 | 每个 Context 的缓存 | 创建 Shader 或 resize 后重建时 |
| Vulkan 帧参数与描述符 | 对应帧槽位拥有 | 该槽位 fence 完成后才重用 |

应用不删除 Shader/Material，引用保持到 Context 销毁。它们不能跨 Context 或线程使用。
参数源描述符和记录只在 setter 调用期间借用；setter 校验失败不改变已有参数。绘制时
复制已经打包的参数，所以“入队 A，修改为 B，再入队 B”保留两个独立结果。图像身份由
Context 所有权保持；这不意味着逐次绘制复制整张纹理内容，纹理更新沿用现有 Image 语义。

默认限制为 64 个 Shader、256 个 Material、每帧 16,384 个材质图像命令，均可通过
`ResourceLimits` 配置。内部默认 Shader/Material 也计入限制。单条参数快照最多 1,024
字节，由当前 16 个字段、每字段最多一个 float4x4 的协议推导。后端只存活跃参数字节。
越界、错误类型、外部资源、错误线程、无法实现的原生接口均明确抛出异常，不切换后端。

## 后端与固定顶点接口

材质作者只编写片段函数。renderer 自己产生几何、UV、裁剪、stencil 和绘制顺序。
固定图像顶点源位于 `shaders/renderer/image_vertex.slang`，使用专用
`renderer-image-vertex-v1` 编译模式，与自定义 `portable-fragment-v1` 的准入边界分开。

| 资源 | Vulkan | OpenGL 4.1 / OpenGLES 3.0 |
| --- | --- | --- |
| 几何记录 | set 0 / binding 0 的现有 SSBO，stride 128 | `gcanvasRenderer`，UBO binding 1，128 字节 |
| 材质参数 | set 1 / binding 0，动态 UBO offset | manifest 的最终块名，UBO binding 0 |
| 源图像与 sampler | set 2 / binding 0、1 | manifest 的组合 sampler，纹理单元 0 |

几何记录严格验证八个 float4 槽位的名称、类型、顺序、偏移和长度。Vulkan 顶点索引使用
`SV_VulkanVertexID` / `SV_VulkanInstanceID`，保留 `firstInstance`，且不引入
`DrawParameters` capability。普通 `SV_InstanceID` 在 Slang 的 SPIR-V 目标会减去
BaseInstance，无法用于现有存储游标。详见
[Slang 的 SPIR-V 系统语义说明](https://docs.shader-slang.org/en/latest/external/slang/docs/user-guide/a2-01-spirv-target-specific.html)。

GL/GLES 的单记录 UBO 变体翻转 Y 轴，沿用现有坐标语义。它不覆盖旧 renderer 的批量
storageBuffer；材质与旧绘制命令交错时恢复原程序、UBO 和纹理状态。图像材质直接绑定
源图像；只在字体、非零圆角图像等旧路径需要时才分配旧 sampler 数组槽位，因此普通
图像不会被旧数组的十个槽位限制。

Vulkan 使用独立的 renderer-only set 0，避免旧 sampler 数组与材质 set 2 同时占用
设备的采样器上限。材质命令在原 storage 索引处执行，保留路径边界、clip 和顺序。
每个帧槽位有动态 UBO arena 和描述符池；参数按设备对齐要求存放，只在该槽位已完成后
重置。外部 render target 继续由宿主负责同步上一帧，并必须明确声明至少 Vulkan 1.1；
物理设备版本也必须满足要求。resize 沿用已有的 device-idle 边界，清理原生管线缓存，
保留 Context 的逻辑 Shader/Material。

颜色矩阵遵循 `saturate(matrix * sampledRGBA + bias)`。RGB 沿用现有
`SrcAlpha / OneMinusSrcAlpha` 合成；attachment 的 alpha 仍沿用两个后端原有的相加并
钳位行为。当前像素参考验证不透明目标上的透明源合成，不将此结果推广为离屏目标的
完整 source-over alpha 语义。参数矩阵的
语义行序、SPIR-V 的物理主序和转置标记由 P1 BindingPlan 统一处理。此阶段不增加隐式
色彩空间转换，也不宣称与浏览器 CSS filter 的所有色彩规则等价。

## 缓存、成本与选择理由

候选方案包括：运行时携带 Slang、为每个后端手写一套材质 shader、继续让普通图像绕开
材质系统，以及当前的离线资产加统一运行时。当前方案保留可复验的离线输入和明确的
设备接口，避免移动端编译器依赖，并让普通图像持续覆盖新路径。代价是增加生成资产的
维护步骤、运行时 CMeta/JSON/SHA 依赖，以及三个后端的资源管理。

缓存匹配包含经过校验的内容与完整绑定元数据；参数值、图像身份变化不会重编程序。
`shader_runtime_stats()` 返回资源数、累计创建的程序/管线数与命中数，供应用诊断和
回归测试使用。resize 后重新创建原生管线会增加累计计数。

本增量按图像命令提交原生 draw，优先保证确定的顺序和快照，不承诺比原有图像批处理
更快。GL 使用两个小 UBO 并依赖 OpenGL 的命令次序保护更新；Vulkan 按帧批量分配存储，
不逐图像分配 VMA buffer。大规模同材质合批及实测性能优化继续作为后续工作。

## 生成、验证与迁移边界

在已有宿主构建上生成并更新内建资产。`HOST_BUILD` 指向宿主构建目录，
`SHADER_TOOLS` 指向着色器工具目录。

```sh
cmake --build "$HOST_BUILD" --target gcanvas_shader_assets
python3 "$SHADER_TOOLS/embed_builtin_assets.py" \
  --asset-root "$HOST_BUILD/gcanvas-shaders" --gcanvas-root gcanvas
```

`--check` 只验证，不改文件。现有 compiler CTest 比较各宿主真正生成的 payload、参数头、
语义与布局；宿主工具二进制不同导致的 provenance/build key 差异保留在各自构建证据中。
错误顶点布局或错误实例语义必须在发布前被拒绝，失败编译保留旧 generation。

现有 model CTest 验证资产载入、CMeta、归属、线程、限制和快照；现有 GPU/GLES 测试及
Android 生命周期 APK 共用数学像素参考，覆盖非对称矩阵、bias、透明输入、源区域、
仿射变换、scissor/convex clip、混合绘制顺序、跨 Context 拒绝、缓存和 resize/Surface。
测试范围由对应实际 CI 日志证明；离线编译通过不能代替 GPU 执行。

非零圆角图像、字体、路径和其他内建 shader 的全面迁移仍由 #85 跟踪。ToadScript
参数绑定、FlexUI 样式属性、效果链、离屏合成和全套 CSS 行为没有在本增量中开放。
回退本增量时关闭 `GCANVAS_BUILD_SHADER_RUNTIME` 并重建，恢复原来的图像路径；由于
Context 虚接口受该编译定义控制，所有链接模块必须使用同一构建配置，不能混用 ABI。
