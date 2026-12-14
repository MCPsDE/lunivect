# 安全策略

> 更新：2026-12-14（GitHub 私密漏洞报告已开启）

## 报告漏洞

请通过 GitHub 的**私密漏洞报告**提交：<https://github.com/cux-rn/lunivect/security/advisories/new>（仓库页面 Security → Report a vulnerability）。**不要公开提 Issue 或 PR**，以免在修复前暴露细节。

报告中请尽量包含：受影响的模块与版本（或提交哈希）、复现步骤或触发输入、你观察到的影响（崩溃、越界读写、拒绝服务等）。

## 处理流程

1. 目标时限：3 个工作日内确认收到；10 个工作日内给出初步评估；90 天内发布修复或公开缓解措施（与报告者协商可调整）。本项目由个人维护，以上为目标而非保证。
2. 修复发布时致谢报告者（报告者同意的前提下）。
3. 受影响的版本、修复版本与 CVE（如适用）记录在发布说明与 GitHub 安全公告中。

## 支持的版本

1.0 之前：只修复 `main` 分支的最新代码。1.0 之后的支持策略在 Phase R（1.0 发布阶段）确定。

## 范围

威胁模型与攻击面见 [docs/security/01-threat-model.md](docs/security/01-threat-model.md)。第三方依赖中的漏洞请同时报告给上游；Lunivect 会跟进更新依赖。

本项目的安全保障手段（长时 fuzz、sanitizer、静态扫描等）见 `DECISIONS.md` 2026-12-14 的安全审查决定。

## 声明

Lunivect 使用 C 实现，不提供内存安全保证。
