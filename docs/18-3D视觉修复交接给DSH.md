# 3D 视觉修复交接（给 DSH）

> 2026-12-13 · Codex 交接。原任务与发版约束见 [17-3D视觉打磨交接.md](17-3D视觉打磨交接.md)。
>
> **当前结论：人物白模的大面积斑块已修复；源码尚未提交，dist 已更新，安装版和资源管理器实际效果尚未验收。请先处理下文缩略图选取问题，再进行安装与人工验收。**

## 一、已完成的修改

### 1. 修正 FBX 的法线与 UV 读取

文件：`src/core/src/scene3d_fbx.cpp`。

原实现用位置顶点的序号直接读取法线和 UV；但项目自带 ufbx 的 `ufbx.h` 说明，这些属性按多边形面角索引，一个位置顶点可以有多个法线或 UV。错配会造成 `qq人扭动.FBX` 的明显斑块，也会破坏 UV 接缝。

现在按面角展开位置、法线和 UV，通过 `ufbx_get_vertex_vec3()` / `ufbx_get_vertex_vec2()` 读取，并让三角形索引指向面角。这样保留原模型的硬边、平滑边和 UV 接缝。现有 `FixNormalDirections()` 仍保留，没有改动；也没有改相机交互、格式分派或取景算法。

注意：面角展开后顶点数及内存占用可能增加；45 万面样本已成功渲染，但更大模型和大量实例的内存、加载时间尚未专项测试。原有扇形三角化和材质处理也未改动。

### 2. 提亮白模暗部

文件：`src/core/src/scene3d_raster.cpp`。

半球光照从 `0.30..0.70` 调整为 `0.38..0.70`，上限、方向光和边缘光保持不变。球体保留渐变，没有看到大面积过曝；最终效果仍请需求方目测验收。

## 二、目前文件状态

- 基础提交：`cb9c9ad`（3D 视觉打磨交接文档）；本次源码修改**尚未提交**。
- 修改：`src/core/src/scene3d_fbx.cpp`、`src/core/src/scene3d_raster.cpp`；另有本文档。
- 已构建并更新 `dist/233View.exe`、`dist/decoders/v233_decoder_scene3d.dll`；分别与 `build` 中对应产物 SHA-256 一致。
- **未更新已安装版本，未发版，未修改版本号、tag 或 Release。**不要把 dist 已更新理解为安装版已更新。
- 样本位于 `samples-3d/`，含需求方素材，不要提交。渲染图位于 `out/`，供本机查看。

## 三、已做的验证

1. 使用本机 MSVC 2022 / Qt 6.8.3 构建整个 `build`，包括 `/MD` 和 `/MT` core、看图器和 3D 解码插件，构建成功。
2. 使用 `build/scene3d_probe.exe` 在 400px 渲染球体、人物、浴缸、FBX / GLB / OBJ / STL 测试样本，均成功。
3. 使用 `F:\modelAsst\3d-columns-collection-of-6-models\source\Pillers\Pillers.fbx`（449,898 面）渲染成功，柱身雕花仍可辨认；该素材同样不要提交。
4. 使用 `build/decoder_probe.exe` 加载新编译的 3D 插件，人物 FBX 的 96px / 256px 解码成功；测试 FBX 和 GLB 的 96px 解码成功。
5. 实际图像：`out/review_qq.png` 为修复前；`out/final_qq人扭动.FBX.png` 为修复后；`out/final_sphere_smooth.glb.png`、`out/final_SM_Bathtub.fbx.png`、`out/final_pillars.png` 为其他样本；`out/plugin_qq_96.png`、`out/plugin_qq_256.png` 为插件输出。

**验证边界：**以上为命令行渲染与插件直调。没有在已安装版本、资源管理器、真实 GUI 中验证，未测试拖拽旋转、滚轮缩放、缓存刷新或所有材质贴图场景。浴缸样本提示缺失 1 张贴图，作为白模检查。

## 四、DSH 优先处理：OBJ / 二进制 STL 缩略图选择

本次运行插件直调时，`test.obj` 和 `test.stl` 均返回 `no decoder claims this file`；同一批文件通过 `scene3d_probe` 的核心加载和渲染成功。这说明核心格式解析可用，但**不能据此认为资源管理器缩略图可用**。

源码线索：

- `src/tools/decoder_probe.cpp` 和 `src/thumb/thumb_provider.cpp` 都通过 `v233::plugin::PickFor(head, size)` 选择解码器。
- `src/core/src/decoder_registry.cpp` 的 `PickFor` 只按文件头调用插件的 `probe`，没有传路径或扩展名。
- `src/decoders/scene3d/scene3d_decoder.cpp` 的 `SniffScore` 能识别 FBX / GLB、部分 glTF JSON 和以 `solid` 开头的 ASCII STL，但当前没有识别一般 OBJ 或二进制 STL 的方式；插件声明扩展名本身并不等于这些文件会被 `PickFor` 选中。
- 缩略图宿主未选中插件时回退 WIC。实际系统可能有其他处理程序或缓存，因此最终以清缓存后的现场检查为准。

请 DSH 设计并实现可靠的选择策略，兼顾路径可用和仅流初始化的场景，避免仅按模糊文件头误选其他解码器；不要假设已注册扩展名就代表调用路径会使用它。修复后用 OBJ、二进制 STL、ASCII STL、FBX、GLB、glTF 和普通图片回归，覆盖 96 / 256 像素，并检查中文路径与资源管理器实际结果。具体实现应遵守当前插件 ABI 和项目兼容要求。

## 五、建议接续步骤

1. 检查并接收上述未提交的源码修改，复核贴图 FBX 的 UV、硬边和平滑边，以及高面数模型的内存与耗时。
2. 处理第四节的解码器选取问题，增加能覆盖该行为的回归验证。
3. 按项目构建流程重新构建，核对 `dist` 中 exe 和插件的哈希；如果文件被占用导致拷贝失败，不要把旧产物当成新产物。
4. 在需求方允许的安装环境更新安装版，然后在资源管理器清理相关缩略图缓存并验证 96 / 256 像素。注意：`tools/diag-thumb.ps1 -ClearCache` 会停止 `dllhost` 并尝试清理 Windows 缩略图缓存，执行前确认影响和使用范围。
5. 用看图器实际打开人物、球体、浴缸和柱子，检查白模轮廓、明暗、贴图、拖拽、滚轮及交互流畅度；把截图和实际结果交给需求方确认。
6. 验收通过前不改版本号、不打 tag、不创建 Release。最终是否安装、提交或发版按需求方指示执行。

## 六、复现命令

在项目根目录运行：

```powershell
build\scene3d_probe.exe 'samples-3d\qq人扭动.FBX' --out 'out\dsh_qq.png' --size 400 --bg E8E8EAFF
build\decoder_probe.exe --decode 'build\decoders' 'samples-3d\qq人扭动.FBX' 'out\dsh_qq_96.png' 96
build\decoder_probe.exe --decode 'build\decoders' 'samples-3d\test.obj' 'out\dsh_obj_96.png' 96
build\decoder_probe.exe --decode 'build\decoders' 'samples-3d\test.stl' 'out\dsh_stl_96.png' 96
```

修复选取问题前，后两条预计报告 `no decoder claims this file`。不要把 `scene3d_probe` 出图成功视为缩略图宿主选取成功。
