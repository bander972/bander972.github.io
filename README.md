# 我的知识小屋 — Hexo + Reimu 二次元知识库/博客

一个仓库搞定：**多级分类的知识库 + 二次元风格博客 + GitHub Actions 自动部署**。
内容全是 Markdown 文件，多机 `git clone` 即可迁移，全程在 GitHub 网页操作即可发文。

## ✨ 特性

- 🎀 **二次元外观**：Reimu（博丽灵梦）主题，自带"少女祈祷中..."加载动画、鼠标点击烟花、灵梦光标
- 📚 **知识库分级**：多级分类（`学习 > 编程 > 前端`），侧边栏分类树导航
- 🔍 **全文搜索**：本地搜索（hexo-generator-searchdb），无需外部服务
- ☁️ **云端托管**：GitHub Pages 免费托管，GitHub Actions 自动构建
- 📝 **纯 Markdown**：内容是 `.md` 文件，多机迁移零成本
- 🌙 **暗色模式**、📦 **RSS 订阅**、🏷️ **标签/归档**

## 🚀 快速开始

### 第一步：推到 GitHub

```bash
cd my-wiki
git init
git add .
git commit -m "初始化知识库"
git branch -M main
git remote add origin https://github.com/你的用户名/你的仓库名.git
git push -u origin main
```

### 第二步：开启 GitHub Pages

1. 进入仓库 **Settings → Pages**
2. **Source** 选择 **GitHub Actions**（不是 Deploy from a branch！）
3. 推送代码后，Actions 会自动构建部署

### 第三步：改配置

编辑 `_config.yml`，把 `url` 改成你的地址：

```yaml
url: https://你的用户名.github.io/你的仓库名
```

提交后，几分钟后访问该地址即可看到网站。

### 第四步：发文

在 GitHub 网页上：进入 `source/_posts/` → **Add file → Create new file** → 写文件名 `my-post.md` → 填内容：

```markdown
---
title: 我的新文章
date: 2026-12-08 20:00:00
categories:
  - 学习
  - 编程
  - 前端
tags:
  - CSS
description: 文章摘要
---

正文内容...
```

提交后 Actions 自动构建，几分钟后网站更新。

## 📂 目录结构

```
my-wiki/
├── _config.yml              # Hexo 站点配置
├── _config.reimu.yml        # 主题配置（二次元外观、搜索、分类卡片）
├── package.json             # 依赖
├── .github/workflows/
│   └── deploy.yml           # GitHub Actions 自动部署
├── scaffolds/
│   └── post.md              # 新建文章模板
└── source/
    ├── _posts/              # 文章（你主要操作这里）
    ├── _data/
    │   ├── avatar/          # 头像图片 (avatar.webp)
    │   ├── covers/          # 随机封面图片
    │   └── covers.yml       # 随机封面外链列表
    ├── about/index.md       # 关于页
    ├── friend/              # 友链页
    │   ├── index.md
    │   └── _data.yml        # 友链数据
    └── images/              # Banner、favicon 等图片
```

## 📚 知识库分级怎么用

用多级 `categories` 实现层级，**数组顺序就是层级**：

```yaml
categories:
  - 学习          # 一级
  - 编程          # 二级
  - 前端          # 三级
```

侧边栏的"分类"小部件会自动展示成树状结构，点击可筛选。

## 🎨 自定义二次元外观

编辑 `_config.reimu.yml`：

| 配置项 | 作用 |
| --- | --- |
| `banner` | 顶部横幅背景图（放 `source/images/banner.webp`） |
| `avatar` | 侧边栏头像（放 `source/_data/avatar/avatar.webp`） |
| `preloader.text.zh-CN` | 加载动画文字（默认"少女祈祷中..."） |
| `firework.enable` | 鼠标点击烟花特效 |
| `reimu_cursor` | 灵梦风格鼠标光标 |
| `subtitle.typing.strings` | 副标题打字机文字 |
| `home_categories` | 首页分类卡片入口 |

## 🔍 搜索功能

已启用本地搜索（`generator_search`），无需任何外部服务。
网站顶部"搜索"按钮直接搜全站文章内容。

## 🖥️ 本地预览（可选）

想本地预览再推（非必须，GitHub Actions 会自动构建）：

```bash
npm install
npx hexo server      # 本地预览 http://localhost:4000
npx hexo generate    # 生成静态文件
```

需要 Node.js 18+。

## 🔗 参考链接

- [Hexo 文档](https://hexo.io/docs/)
- [hexo-theme-reimu](https://github.com/D-Sketon/hexo-theme-reimu)
- [Reimu 演示站](https://d-sketon.github.io)
- [reimu-template 模板仓库](https://github.com/D-Sketon/reimu-template)
