# ADR-0022: 3D 模型导入依赖选型（`cgltf` 与轻量 OBJ 解析器）与安全硬上限

- 状态：**Accepted（2026-12-15，Claude，PR #263；OQ-1–OQ-3 均采用方案 A）**
- 日期：2026-12-15
- 提出：Neon
- 审查者：Claude（首席架构师）
- 关联任务 / ADR / RFC：`T6-ADR-02`、`T6-DEP-01`、`T6-RFC-02`（`RFC-0024`）、`T6-S3D-01`、`T6-VAL-01`、`docs/architecture/04-modules.md`、`docs/architecture/14-dependencies.md`、`docs/rendering/03-renderer3d-scene3d.md`、`docs/tasks/phase5-7-taskbook.md`（§2 第 6 项、§4.2）、`docs/security/02-parser-self-audit.md`

---

## 1. 背景与前提

按负责人 2026-12-14 决定（`DECISIONS.md`、`ROADMAP.md`），Lunivect 1.0 纳入 Phase 6（`Render3D`、`Scene3D`、`Viewport3D` 与 `apps/model-viewer`）。`docs/rendering/03-renderer3d-scene3d.md` §3、§6 要求：

1. 支持 **glTF 2.0**（`.gltf` + `.glb`，含 PBR 金属度-粗糙度材质、节点层级、相机、光源、骨骼蒙皮、变形目标与关键帧动画）以及轻量 **Wavefront OBJ（+ MTL）** 模型导入；
2. 3D 模型导入器不得强耦合进 `Lunivect::Render3D` 核心，归属可选扩展 **`Lunivect::Ext::ModelImport`**，关闭时不链接任何解析代码；
3. 模型文件属于**不可信外部输入**（`AGENTS.md` §4），必须具备完备尺寸/数量硬上限、路径穿越拒载、`LnvAllocator` 统一托管与 libFuzzer 持续模糊测试目标（`fuzz_gltf`、`fuzz_obj`）。

按 `AGENTS.md` §2 第 7 条与 `docs/architecture/14-dependencies.md` §2 第 1 条，在 `T6-DEP-01` 入库 `cgltf` 与 `T6-RFC-02` 定义 `RFC-0024` 之前，本 ADR 完成依赖选型、模块边界、OBJ 范围、安全硬上限与 fuzz 方案定案。

---

## 2. 决策 1：glTF 2.0 解析器采纳 `cgltf` v1.15（MIT）

### 2.1 候选对比

| 候选库 | 语言 / 集成方式 | 许可证 | 传递依赖 | 内存与 IO 钩子 | 二进制体积量级 | 结论 |
|---|---|---|---|---|---|---|
| **`cgltf` v1.15** | 纯 C99/C11 单头文件（`cgltf.h`，202,865 B 源码） | **MIT** | **0**（内置轻量 `jsmn` 风格 JSON 扫描） | 原生 `cgltf_options::memory` 与 `cgltf_options::file` 回调，零隐藏 `malloc`/`fopen` | 估计 ~40–70 KiB（x64 Release，待 `T6-DEP-01` 实测） | **采纳** |
| `tinygltf` | C++11 头文件 | MIT | 强依赖 `nlohmann/json`（大头文件、编译慢、默认用 C++ 异常）+ `stb_image` | 全局/宏式替换，不够洁净 | ~250–400 KiB | 否决（C++ 异常与冗余 JSON/图片依赖） |
| `fastgltf` | C++17 库 | MIT | 依赖 `simdjson`（约 150 KiB+ C++） | PMR / 回调，集成重 | ~300+ KiB | 否决（为轻量导入引入过大 C++ 依赖栈） |
| `Assimp` | 大型 C++ 多格式库 | BSD-3-Clause | 庞大（zlib/pugixml 等多格式） | 复杂 | 数 MB | 否决（严重违背 `14-dependencies.md` §2 第 2 条与大攻击面风险） |
| 全自研 glTF 2.0 解析器 | C17 | MIT | 0 | 完全可控 | ~40–60 KiB | 否决（glTF 2.0 JSON schema、稀疏 accessor、base64、扩展与校验边界琐碎，重复造轮子收益低） |

### 2.2 `docs/architecture/14-dependencies.md` 全部列核验（核验日期：2026-12-15）

| 依赖 | 核验版本（日期） | 许可证（SPDX） | 用途 / 模块 | 必须？ | 平台 | 再分发义务 | 静态链接 | 体积量级 | 主要安全风险 | 替代方案 | 未来自研？ |
|---|---|---|---|---|---|---|---|---|---|---|---|
| **cgltf**（`jkuhlmann/cgltf`） | **v1.15**（2025-02-09 发布，附注标签 `v1.15` `bbeb5b0b070ddacddac6852fb72143eb68454937` → 提交 `360db1a95480fe102ae9c69b27c5d101167ff5ba`，单文件 `cgltf.h` 202,865 B） | **MIT**（仓库 `LICENSE`） | glTF 2.0（`.gltf`/`.glb`）结构与二进制解析 / 可选扩展 `Lunivect::Ext::ModelImport` | 否（仅 `LNV_ENABLE_MODEL_IMPORT=ON`） | 全部（Win / Linux / macOS / Android / iOS） | 保留 MIT 版权与许可声明（接入 `MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt`） | ✓（单私密 C 翻译单元 `CGLTF_IMPLEMENTATION`，隐藏符号零导出，仅 `LNV_ENABLE_MODEL_IMPORT=ON` 时编入） | 估计 ~40–70 KiB（x64 Release，待 `T6-DEP-01` 实测替换） | 不可信 `.gltf`/`.glb` 与外部 URI 解析（外层硬上限 + 沙盒 FS + `cgltf_validate` + `fuzz_gltf`） | `tinygltf` / `fastgltf`（C++ 偏重） | 否 |

官方出处（2026-12-15 经 GitHub API 实测核验）：
- 仓库与发行：<https://github.com/jkuhlmann/cgltf>、<https://github.com/jkuhlmann/cgltf/releases/tag/v1.15>；
- 锁定提交：`360db1a95480fe102ae9c69b27c5d101167ff5ba`（`cgltf.h` git blob `78ea905f0230a36fae4b7ac69cd70a61296689f0`）；
- 许可证：<https://github.com/jkuhlmann/cgltf/blob/v1.15/LICENSE>（SPDX `MIT`）。

*(入库工作归 `T6-DEP-01`：按 `AGENTS.md` §3 第 7 条从官方源拉取 `cgltf.h` 与 `LICENSE`，核对提交与 SHA-256，登记至 `third_party/MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt`，并确认 `shared.exports` 零 `cgltf_*` 符号泄露。)*

### 2.3 `cgltf` 集成与隔离规则

1. **零导出符号**：`cgltf.h` 仅在扩展模块内部单个私有 C17 编译单元（定义 `#define CGLTF_IMPLEMENTATION`）中编译；GCC/Clang 使用 `-fvisibility=hidden`，MSVC 不加 `__declspec(dllexport)`，确保 `liblunivect` 共享库与静态库不暴露任何 `cgltf_*` 符号（由 `shared.exports` 测试验证）。
2. **统一托管分配器（`LnvAllocator` + 大小前缀头 + 总预算）**：
   - `cgltf_options::memory.alloc_func(void *user, cgltf_size size)` 与 `free_func(void *user, void *ptr)` 不在 `free_func` 回传字节数；
   - 按 `ADR-0016`（SpeexDSP 分配器钩子）同款模式，在分配块前置 16 字节对齐的大小前缀头（记录请求大小与对齐），通过 `lnv_alloc` / `lnv_free` 逐字节精确配对，并在包装器上下文中维护本次导入的累计分配字节数与**内存预算硬上限**（超限时直接返回 `NULL`，触发 `cgltf_result_out_of_memory` → `LNV_ERR_OUT_OF_MEMORY`，杜绝 JSON 放大攻击）。
3. **禁止原生 `stdio` 直读**：
   - 始终通过 `cgltf_options::file.read` / `release` 接入 Lunivect 的 `const LnvFileSystem *`（见 §5.2 沙盒路径规则），绝不调用 `cgltf_parse_file` 或 `cgltf_load_buffers` 的默认 `fopen` 实现。
4. **强制结构校验**：
   - 每次 `cgltf_parse` 成功后必须先调用 `cgltf_validate(data)`，失败即拒绝并返回 `LNV_ERR_INVALID_DATA`，防止越界索引或畸形 bufferView 进入下游构建代码。
5. **1.0 支持的 glTF 2.0 扩展范围**：
   - 1.0 基线支持 glTF 2.0 核心规范（PBR 金属度-粗糙度、多原语网格、稀疏 accessor、节点层次、TRS/矩阵、正交/透视相机、蒙皮、变形目标、关键帧动画）以及 `cgltf` v1.15 原生解析的 3 项轻扩展：`KHR_materials_unlit`、`KHR_texture_transform`、`KHR_lights_punctual`；
   - **1.0 不引入** Draco（`KHR_draco_mesh_compression`）、meshopt（`EXT_meshopt_compression`）或 KTX2/Basis（`KHR_texture_basisu`）等额外重依赖。若模型的 `extensionsRequired` 包含未支持扩展，依 glTF 2.0 规范返回 `LNV_ERR_UNSUPPORTED`（见 §7 **OQ-3**）。

---

## 3. 决策 2：模块归属与零链接裁剪（`Lunivect::Ext::ModelImport`）

1. **与 `Render3D` 核心解耦**：
   - `Lunivect::Render3D`（`src/render3d/`）仅依赖 `Lunivect::GPU`，负责网格、材质、灯光、阴影、相机、渲染管线与后处理，**绝不**包含 `cgltf` 或 OBJ 文件解析代码；
   - `Lunivect::Scene3D`（`src/scene3d/`）仅依赖 `Lunivect::Render3D` 与 `Lunivect::Animation`，负责场景节点树、变换层级、骨架动画驱动与运行时对象池；
   - 模型导入器独立为可选扩展目标 **`Lunivect::Ext::ModelImport`**（受 CMake 选项 `LNV_ENABLE_MODEL_IMPORT` 控制，当 `LNV_ENABLE_SCENE3D=OFF` 时强制为 `OFF`），同时提供 glTF 2.0 与 Wavefront OBJ 导入入口，避免以单一格式命名造成误导且便于后续扩展其他格式。
2. **模块依赖边登记**：
   - 依据 `docs/architecture/04-modules.md` 与 `tools/checks/modules.json`，`Lunivect::Ext::ModelImport`（模块键 `ext_model_import`）依赖 `Scene3D`（传递使用 `Render3D`/`GPU`/`Animation`/`Core`）与**可选 `Image`**（用于解码内嵌/外部 PNG 与 JPEG 纹理；无 `Image` 时跳过纹理像素解码或仅返回纹理引用元数据，由 `RFC-0024` 细化）。
   - 源码置于独立扩展目录 **`src/ext/model_import/`**，拟用头文件 `include/lunivect/ext/model_import.h`（最终位置仍由 `RFC-0024` 确定），与 `Lunivect::Ext::Viewport3D` 等扩展目录对称，且在 `modules.json` 独立声明依赖边（见 §7 **OQ-1** 定案）。
3. **零链接守卫**：
   - 关闭 `LNV_ENABLE_MODEL_IMPORT=OFF` 时，三桌面与 Android 构建均不得链接 `cgltf` 或 OBJ 导入符号（在 `T6-S3D-01` 纳入与 `Game2D`/`Media` 同款的零链接正反证检查）。

---

## 4. 决策 3：轻量 Wavefront OBJ（+ MTL）解析器范围

不引入第三方 OBJ 库（如 `tinyobjloader` C++），在 `Lunivect::Ext::ModelImport` 内以纯 C17 编写约 600–900 行的受限 OBJ/MTL 解析器，零新增外部依赖，共享 `cgltf` 路径的网格/材质产出与安全上限：

1. **支持子集**：
   - 几何数据：`v x y z`（3 浮点位置，可选第 4 齐次分量 `w` 非 0 时归一化或忽略多余顶点色）、`vt u v`（2 浮点纹理坐标，允许第 3 分量被忽略）、`vn nx ny nz`（3 浮点法线）；
   - 面与分组：`f`（支持 `v`、`v/vt`、`v//vn`、`v/vt/vn` 四种写法，支持正索引与负相对索引，四边形与凸多边形按扇形三角化，顶点数受硬上限约束）、`o`（对象名）、`g`（分组名）；
   - 材质引用：`mtllib`、`usemtl`；极简 MTL 子集：`newmtl`、`Kd`（映射为 PBR `baseColorFactor`）、`Ks`/`Ns`（粗略换算默认粗糙度）、`d`/`Tr`（不透明度）、`map_Kd`（基础色纹理）、`map_Bump`/`bump`（法线/凹凸贴图路径，可忽略 `-bm` 之外的未知开关）；
   - **与 locale 无关解析**：所有浮点数必须经 `Lunivect::Core` 的 `lnv_parse_f64`（`#182`）解析，严禁调用 `strtof`/`strtod`/`sscanf`（避免德语等 `LC_NUMERIC` 逗号小数点破坏解析）。
2. **明确非目标**：
   - 不支持自由曲面/NURBS（`vp`、`cstype`、`deg`、`curv`、`surf`、`parm`、`trim`）、不解析平滑组插值（无 `vn` 时按面法线或平滑法线统一生成选项）、不执行任意行内宏/脚本、不转换非 UTF-8 本地代码页（非法 UTF-8 名称按替换或拒收处理，不产生未定义行为）。

---

## 5. 决策 4：不可信输入安全硬上限与路径沙盒

所有导入入口（glTF、GLB、OBJ、MTL）均按不可信输入设计，前置检查全部发生在分配或展开之前，所有字节尺寸计算使用 `lnv_mul_overflow_u64` / `lnv_add_overflow_u64`：

### 5.1 默认硬上限表（调用方可在 `RFC-0024` 选项结构中**向下收紧**，不得突破系统硬顶）

| 维度 | 默认上限 | 硬顶（不可超过） | 超限返回码 |
|---|---|---|---|
| 单文件输入字节数（`.gltf`/`.glb`/`.obj`/`.mtl`） | `64 MiB` | `256 MiB` | `LNV_ERR_LIMIT_EXCEEDED` |
| GLB JSON chunk / `.gltf` 文本字节数 | `16 MiB` | `32 MiB` | `LNV_ERR_LIMIT_EXCEEDED` |
| 单次导入总 CPU 临时分配预算（含 `cgltf` 与展开缓冲） | `256 MiB` | `512 MiB` | `LNV_ERR_OUT_OF_MEMORY` / `LNV_ERR_LIMIT_EXCEEDED` |
| 外部引用缓冲总字节数（含 `data:` URI 解码后） | `128 MiB` | `256 MiB` | `LNV_ERR_LIMIT_EXCEEDED` |
| 节点总数（`nodes`） | `65,536` | `65,536` | `LNV_ERR_LIMIT_EXCEEDED` |
| 场景树最大嵌套深度（含环检测） | `128` | `128` | `LNV_ERR_INVALID_DATA`（成环） / `LNV_ERR_LIMIT_EXCEEDED` |
| 网格数（`meshes`） / 单网格原语数（`primitives`） | `16,384` / `1,024` | `16,384` / `1,024` | `LNV_ERR_LIMIT_EXCEEDED` |
| 单次导入总顶点数 / 总索引数 | `4,000,000` / `12,000,000` | `8,000,000` / `24,000,000` | `LNV_ERR_LIMIT_EXCEEDED` |
| 材质数 / 纹理与图片数 | `4,096` / `4,096` | `4,096` / `4,096` | `LNV_ERR_LIMIT_EXCEEDED` |
| 骨架数（`skins`） / 单骨架关节数（`joints`） | `1,024` / `256` | `1,024` / `256` | `LNV_ERR_LIMIT_EXCEEDED` |
| 动画数 / 单动画通道数 / 单原语变形目标数 | `1,024` / `16,384` / `8` | `1,024` / `16,384` / `8` | `LNV_ERR_LIMIT_EXCEEDED` |
| 单张纹理像素尺寸与解码字节数 | 复用 `Lunivect::Image`（`Wuffs`：`≤ 16384×16384` 且符合其总像素上限） | 同 `Lunivect::Image` | 透传 `Image` 错误码 |
| OBJ 单行最大字节数 / 单 `f` 面最大顶点数 | `64 KiB` / `256` | `64 KiB` / `256` | `LNV_ERR_LIMIT_EXCEEDED` |
| OBJ 总行数 / `mtllib` 引用个数 | `4,000,000` / `16` | `4,000,000` / `16` | `LNV_ERR_LIMIT_EXCEEDED` |

### 5.2 外部 URI、路径穿越与数值安全规则

1. **外部文件默认禁用与严格沙盒**：
   - 纯内存导入默认禁止读取任何外部文件（`allow_external_files = false`）；
   - 启用外部资源读取（`.gltf` 的 `.bin`/纹理 URI 或 `.obj` 的 `mtllib`/`map_*`）时，必须经调用方显式提供的 `const LnvFileSystem *`（从磁盘路径打开时由导入器用 `lnv_dir_fs_create` 锁定模型所在目录作为沙盒根目录）；
   - 所有相对路径必须先经 `lnv_path_normalize` 校验：拒绝含 `..`、前导 `/` 或 `\`、驱动器盘符、UNC 路径、NUL 字节、以及 Windows 保留设备名（`CON`/`NUL`/`PRN`/`AUX`/`COM1`–`9`/`LPT1`–`9`，复用 `#192` Core 统一规则）；POSIX 沙盒由 `lnv_dir_fs_create` 强制 `O_NOFOLLOW` / `RESOLVE_BENEATH`（`#189`）阻断符号链接逃逸。
2. **URI 协议白名单**：
   - 仅接受无协议的相对路径与 `data:` URI（仅 `application/octet-stream`、`application/gltf-buffer`、`image/png`、`image/jpeg` + `;base64,`）；
   - 无条件拒绝 `http://`、`https://`、`ftp://`、`file://` 及任意其他协议（返回 `LNV_ERR_UNSUPPORTED` 或 `LNV_ERR_INVALID_DATA`），导入器**绝不发起网络请求**；
   - `cgltf_decode_uri` 百分号解码之后**必须再次**过 `lnv_path_normalize`（防 `%2e%2e%2f` 双重编码穿越），解码出 NUL 字节 `%00` 一律拒收。
3. **数值与几何健壮性**：
   - 拒绝或清洗 `NaN`/`Inf` 变换矩阵、零长度四元数与负缩放异常，避免破坏下游包围盒、光线/视锥剔除或触发 UBSan 浮点转整型溢出；
   - 全部 accessor 索引在拷贝时校验 `< vertex_count`（即使 `cgltf_validate` 已跑过，仍在转换边界做二次防御检查）；
   - 稀疏 accessor、交错 stride 与非对齐偏移全部使用安全字节读取（`memcpy`），无未对齐指针强转。

---

## 6. 决策 5：Fuzz 测试与 G-07 接入方案

在 `T6-S3D-01` 实现导入器时，同步交付两项 libFuzzer 目标并纳入仓库守卫与 CI：

1. **`tests/fuzz/fuzz_gltf.c`**（语料目录 `tests/fuzz/corpus/gltf/`）：
   - 覆盖 `.glb` 二进制与 `.gltf` 文本（含内嵌 `data:` base64 buffer/image 与畸形 URI），使用内存只读 `LnvFileSystem` 桩模拟多文件（以分隔符拆分主文件与外部 `.bin`/`.png`）；
   - 启用紧缩的 fuzz 预算上限（如单次输入最大分配 4 MiB、顶点 ≤ 16,384），并在每次 `LLVMFuzzerTestOneInput` 结束时用 `LnvTrackingAllocator` 断言 `live_bytes == 0`；
   - 以全量选项组合（含节点遍历、网格展开、动画采样、皮肤校验）运行在 Linux ASan + UBSan 下。
2. **`tests/fuzz/fuzz_obj.c`**（语料目录 `tests/fuzz/corpus/obj/`）：
   - 覆盖 `.obj` 与内联 `.mtl`（经内存桩 `LnvFileSystem` 注入 `mtllib`），同样每轮断言 `LnvTrackingAllocator` `live_bytes == 0`；
   - 语料种子包含手工构造的最小合法三角面/四边形/负索引/带 MTL 样例，以及路径穿越（`mtllib ../CON.mtl`）、超长行、极端浮点指数、超大负索引等畸形样例（全部原创 MIT 许可，不入库来源不明模型）。
3. **门禁接入**：
   - 两项目标登记进 `tools/checks/check_repo.py` fuzz 列表守卫、`.github/workflows/ci.yml` 4 分片 60 s Fuzz 冒烟与 `.github/workflows/fuzz-extended.yml`（供 `TR-SEC-01` G-07 长时饱和门禁跑满）。

---

## 7. 架构决策定案（已定案，Claude，2026-12-15）

1. **OQ-1（已定案，Claude，2026-12-15：采用方案 A 并更名为 `Lunivect::Ext::ModelImport`）**：
   - 统一命名为 **`Lunivect::Ext::ModelImport`**（同时导入 glTF 2.0 与 OBJ，便于后续扩展其他格式）；源码置于独立扩展目录 `src/ext/model_import/`，受 CMake 选项 `LNV_ENABLE_MODEL_IMPORT` 控制，在 `tools/checks/modules.json` 新增 `ext_model_import`（依赖 `scene3d`，可选 `image`），拟用头文件 `include/lunivect/ext/model_import.h`（最终头文件位置仍由 `RFC-0024` 确定）。fuzz 目标按格式区分，保持 `fuzz_gltf` 与 `fuzz_obj` 不变。
   - *(已否决方案 B：`src/scene3d/import/` 子目录。)*
2. **OQ-2（已定案，Claude，2026-12-15：采用方案 A）**：
   - `Lunivect::Ext::ModelImport` 作为可选运行时库提供直接加载能力（满足 `apps/model-viewer` 拖放打开 `.gltf`/`.glb`/`.obj` 与用户工具应用需求），所有入口强制执行 §5 硬上限与 §6 fuzz 门禁；离线工具若后续需要预处理可复用同一库。
   - *(已否决方案 B：仅限离线转换工具、运行时不提供导入。)*
3. **OQ-3（已定案，Claude，2026-12-15：采用方案 A）**：
   - 严格遵循 glTF 2.0 规范——`extensionsRequired` 中出现 1.0 不支持的扩展（如 Draco/meshopt/KTX2）直接返回 `LNV_ERR_UNSUPPORTED`；`extensionsUsed` 中未支持的可选扩展忽略并记警告；`allow_external_files` 默认 `false`，仅在显式开启且通过沙盒 `LnvFileSystem` 时读取外部 `.bin`/纹理/`.mtl`。
   - *(已否决方案 B：允许忽略未知 `extensionsRequired` 尽力加载，因在缺数据时返回"成功"不可接受。)*

---

## 8. 后果与风险

- **正面**：零 C++ 异常/重 JSON 依赖，静态链接增量仅 ~40–70 KiB，`LnvAllocator` + `LnvFileSystem` 完全统一，关闭开关时零链接侵入；同时覆盖 Model Viewer 所需的 glTF 2.0 完整核心与轻量 OBJ。
- **风险与缓解**：
  - `cgltf` 历史上偶有畸形 JSON/稀疏 accessor 边界 bug → 通过外层总分配预算 + `cgltf_validate` + `fuzz_gltf`（ASan+UBSan G-07 长时饱和）与上游 CVE 7 日响应规则（`14-dependencies.md` §2 第 6 条）缓解；
  - 1.0 不含 Draco/KTX2 压缩 glTF 支持 → 在 `apps/model-viewer` 文档与错误消息中明确提示用户使用未压缩 glTF 2.0 / GLB，Draco/KTX2 按需留 1.x 另写 ADR 评估。
