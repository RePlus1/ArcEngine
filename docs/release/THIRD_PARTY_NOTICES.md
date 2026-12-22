# 第三方、示例与分发许可审计

审计日期：2026-12-06。ArcEngine 自有源码、文档与未单列的自制示例采用 MIT，按项目所有者本次明确确认实施；现有 CC0 声明和第三方条款保持。根目录 LICENSE、NOTICE.md 为项目授权入口；MIT 标准文本参见 [OSI](https://opensource.org/license/mit)。

## 可追溯清单

实际安装版本以当前 `build/windows-vcpkg/vcpkg_installed/vcpkg/status` 与各 `share/<port>/vcpkg.spdx.json` 为准，而非仅看 vcpkg.json。SPDX 的 `dataLicense=CC0-1.0` 是元数据许可，不能当作库许可；`licenseDeclared=NOASSERTION` 也不表示可任意分发。完整原文与嵌入第三方条款以各 port 的 copyright 为准。

直接依赖包括 bgfx、Box2D、Catch2、cgltf、GLM、Jolt、miniaudio、nlohmann-json、SDL3、Lua、sol2、spdlog、QtBase。Catch2 和 shaderc 等属于测试/构建工具；收集全部已安装 notice 不代表 Player 使用了全部依赖。间接依赖、精确版本、来源 URL、notice 哈希及实际包覆盖写入本轮机器可读审计报告。

便于随源码和载荷查阅的版本/来源/notice 哈希见 [34 项依赖清单](../DEPENDENCY_LICENSE_INVENTORY.json)。其中 11 项没有可匹配的本地端口 manifest，机器清单保留 NOASSERTION，不冒充已从端口确认许可表达式；原 copyright 全部存在并逐字节验证。只读核对的原文包括 Box2D/Jolt/Lua/nlohmann-json/sol2 的 MIT、double-conversion 的 BSD 条款、lodepng 的 zlib 风格条款、miniaudio 的双许可、SPIRV-Cross 的 Apache-2.0 与 SPIRV-Headers 的多文件条款；OpenGL Registry 的 notice 要求按头文件查看，它属于开发资料，不能把该提示误称为所有文件的统一许可证。

步骤 9 审计时 `vcpkg.json` 项目 version-semver 为历史 0.6.0、运行时为 0.8.0。随后步骤 10 经用户明确允许一次受控配置，源码、项目 manifest 与缓存同步为 1.0.0 候选版，固定 VCPKG_MANIFEST_INSTALL=OFF，已安装依赖清单不变；不因此声明正式发布或豁免性能门槛。

编辑器载荷在 `Release/ThirdPartyNotices/<port>/copyright` 保存全部已安装原文与可用 SPDX。游戏导出在 `ThirdPartyNotices/<port>.txt` 保存全部原文，并带 `ArcEngine-MIT.txt`。两种布局不同，均须通过原文哈希核对；不能只检查 notice 数量大于零。

## Qt

当前已安装 QtBase 6.11.3#1，编辑器动态使用 Core、Gui、Widgets、Windows 平台插件及打包的图像/样式插件。Player 不含 Qt。Qt 自身及其嵌入第三方许可原文来自安装 share；项目 MIT 不覆盖 Qt。[Qt 官方要求](https://www.qt.io/development/open-source-lgpl-obligations)说明 LGPL 分发需要保留权利/许可声明、完整对应源码（含修改）或适当的书面提供方式，并允许用户替换/重新链接库及运行修改版。

本轮载荷新增 `ThirdPartySources/qtbase`，使用既有 D 盘缓存的 Qt 源码压缩包，按已安装资源元数据验证 SHA-512；端口配方及补丁逐文件核对已安装 SPDX 的 SHA-256，再随包携带源码、配方、补丁、已安装 CMake helper 与来源记录。没有下载、解压、安装或重编 Qt。若缓存缺失或哈希不匹配，打包直接失败，不用同版本近似源码代替。

随包 README 明确 Qt 的使用及许可位置，保留兼容 DLL/插件替换和调试权利；没有新增限制修改版运行的签名锁。最终发布仍需按实际模块、最终二进制和完整构建修改核对对应源码，不把自动哈希审计称为法律合规认证，也不把本机载荷当成已经发布的源码下载服务。

## MSVC、系统库与安装工具

MSVC app-local DLL 来自缓存中记录的 D 盘 Visual Studio x64 Redist 目录，不从 System32 搜集或下载。实际 DLL 文件/hash 与源 Redist 对照；Debug CRT 不分发。具体分发资格以安装工具的许可及 [VS 2022 REDIST 清单](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution)为准，项目 MIT 不重新授权这些 DLL。系统 DLL 只记录依赖，不复制进包。

Inno Setup 是构建安装器的工具，不把其编译器目录带进载荷。本轮只生成/检查 payload，不安装工具、不生成正式 1.0 发布或运行卸载；最终 setup 的内嵌工具声明、安装/卸载与目标机验证在步骤 10。

## 素材与排除项

| 路径 | 授权/处理 |
|---|---|
| 自制源码、脚本、场景、音效、着色器、未单列的示例资料 | MIT；按根目录 LICENSE/NOTICE 范围 |
| ModelSample/Assets/Models | 已有 CC0-1.0，保留原 LICENSE.txt |
| CharacterSample 几何、Lua 与场景 | 保留其 README 的 CC0-1.0 声明 |
| tests/models/contract-v1 | 保留 CC0-1.0 LICENSE 与 manifest；不随编辑器/游戏安装包分发测试夹具 |
| Dani、Glitch 等外部性能素材 | 不在自制素材 MIT 授权范围，不加入官方模板或安装载荷 |
| 用户导入素材、用户新游戏、模型输出及 API 服务 | 不由 ArcEngine MIT 自动授权，须由使用者核对各自来源和条款 |

编辑器只分发四个明确的源模板目录，空白 2D/3D 在服务层生成；不带 `.arc`、个人存档、Editor.ini、API 配置、模型密钥、PDB、ArcTests 或外部性能夹具。新模板生成的 `Assets/ArcEngineSample.LICENSE.txt` 仅覆盖原样板内容，已有 CC0 原文另留，不给用户新增内容指定许可。
