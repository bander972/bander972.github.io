---
title: Introduction to HTML
date: 2019-10-10 10:00:00
author: 矢量薄荷
categories:
  - 学习
  - 编程
  - 前端
tags:
  - HTML
  - 基础
description: HTML 基础标签速查与用法详解，从文档结构到常用标签的完整介绍。
---

> 本文为历史文章迁移，原作者 Brain Zhang，原发布于 2019-10-10。

## 一、HTML 是什么

HTML（HyperText Markup Language，超文本标记语言）是用来描述网页的一种语言。它通过一系列标签（tag）来定义网页的结构和内容。

## 二、HTML 标签速查表

| 标签 | 描述 |
| --- | --- |
| `<!-- -->` | 定义注释 |
| `<!DOCTYPE>` | 定义文档类型 |
| `<a>` | 定义锚（超链接） |
| `<abbr>` | 定义缩写 |
| `<address>` | 定义地址元素 |
| `<area>` | 定义图像映射区域 |
| `<article>` | 定义独立文章 |
| `<aside>` | 定义页面内容之外的内容 |
| `<audio>` | 定义音频 |
| `<b>` | 定义粗体文本 |
| `<base>` | 定义页面默认链接地址 |
| `<bdi>` | 定义文本方向隔离 |
| `<bdo>` | 定义文本方向 |
| `<blockquote>` | 定义长引用 |
| `<body>` | 定义文档主体 |
| `<br>` | 定义换行 |
| `<button>` | 定义按钮 |
| `<canvas>` | 定义画布 |
| `<caption>` | 定义表格标题 |
| `<cite>` | 定义引用 |
| `<code>` | 定义计算机代码 |
| `<col>` | 定义表格列属性 |
| `<colgroup>` | 定义表格列组 |
| `<data>` | 定义数据值 |
| `<datalist>` | 定义输入选项列表 |
| `<dd>` | 定义定义列表中定义描述 |
| `<del>` | 定义删除文本 |
| `<details>` | 定义额外细节 |
| `<dfn>` | 定义定义项目 |
| `<dialog>` | 定义对话框 |
| `<div>` | 定义文档分区 |
| `<dl>` | 定义定义列表 |
| `<dt>` | 定义定义列表项目 |
| `<em>` | 定义强调文本 |
| `<embed>` | 定义嵌入内容 |
| `<fieldset>` | 定义字段集 |
| `<figcaption>` | 定义 figure 标题 |
| `<figure>` | 定义媒介内容分组 |
| `<footer>` | 定义页脚 |
| `<form>` | 定义表单 |
| `<h1>`–`<h6>` | 定义标题 |
| `<head>` | 定义文档头部 |
| `<header>` | 定义页眉 |
| `<hr>` | 定义水平线 |
| `<html>` | 定义 HTML 文档 |
| `<i>` | 定义斜体文本 |
| `<iframe>` | 定义内联框架 |
| `<img>` | 定义图像 |
| `<input>` | 定义输入控件 |
| `<ins>` | 定义插入文本 |
| `<kbd>` | 定义键盘文本 |
| `<label>` | 定义标签 |
| `<legend>` | 定义字段集标题 |
| `<li>` | 定义列表项 |
| `<link>` | 定义资源引用 |
| `<main>` | 定义主要内容 |
| `<map>` | 定义图像映射 |
| `<mark>` | 定义标记文本 |
| `<menu>` | 定义菜单列表 |
| `<meta>` | 定义元信息 |
| `<meter>` | 定义度量衡 |
| `<nav>` | 定义导航链接 |
| `<noscript>` | 定义无脚本替代内容 |
| `<object>` | 定义内嵌对象 |
| `<ol>` | 定义有序列表 |
| `<optgroup>` | 定义选项组 |
| `<option>` | 定义下拉列表选项 |
| `<output>` | 定义输出类型 |
| `<p>` | 定义段落 |
| `<param>` | 定义对象参数 |
| `<pre>` | 定义预格式文本 |
| `<progress>` | 定义任务进度 |
| `<q>` | 定义短引用 |
| `<rp>` | 定义 ruby 不支持时显示内容 |
| `<rt>` | 定义 ruby 注释解释 |
| `<ruby>` | 定义 ruby 注释 |
| `<s>` | 定义加删除线文本（不推荐） |
| `<samp>` | 定义计算机代码样本 |
| `<script>` | 定义客户端脚本 |
| `<section>` | 定义 section |
| `<select>` | 定义下拉列表 |
| `<small>` | 定义小号文本 |
| `<source>` | 定义媒介源 |
| `<span>` | 定义文档中的节 |
| `<strong>` | 定义强调文本 |
| `<style>` | 定义样式信息 |
| `<sub>` | 定义下标文本 |
| `<summary>` | 为 details 定义可见标题 |
| `<sup>` | 定义上标文本 |
| `<table>` | 定义表格 |
| `<tbody>` | 定义表格主体 |
| `<td>` | 定义表格单元格 |
| `<textarea>` | 定义多行文本输入 |
| `<tfoot>` | 定义表格表注 |
| `<th>` | 定义表头单元格 |
| `<thead>` | 定义表头内容 |
| `<time>` | 定义日期/时间 |
| `<title>` | 定义文档标题 |
| `<tr>` | 定义表格行 |
| `<track>` | 定义文本轨道 |
| `<u>` | 定义下划线文本（不推荐） |
| `<ul>` | 定义无序列表 |
| `<var>` | 定义文本变量 |
| `<video>` | 定义视频 |
| `<wbr>` | 定义可能的换行符 |

## 三、具体介绍

### 1. style 属性

`style` 属性可以跟在定义文本的标签里：

```html
<p style="text-align:center; color:red;">这是一段文本</p>
```

进阶之后可以使用 CSS 样式来选择：

```html
<h1 style="font-family:verdana">A heading</h1>
<h1 style="text-align:center">This is a heading</h1>
```

`style` 属性淘汰了旧的 `<font>` 标签和 `align` 属性。

相关属性：`align`（对齐方式）、`bgcolor`（背景颜色）、`color`（文本颜色）。

### 2. 物理样式

`<b>` `<sup>` `<sub>` `<hr>` `<u>` `<i>` `<big>` `<small>` 均为物理样式。

### 3. 逻辑样式

`<strong>` `<em>` `<samp>` 等为逻辑样式。

### 4. HTML 图像

HTML 图像是通过 `<img>` 标签进行定义的。图像的名称和尺寸是以属性的形式提供的，且 `<img>` 标签必须有 `src` 属性，`width`/`height` 分别定义图片宽度和高度。

### 5. pre 标签

`pre` 元素可定义预格式化的文本，很适合显示计算机代码。被包围在 `<pre>` 中的文本通常会保留空格和换行符，且呈现为等宽字体。

> 可以导致段落断开的标签**绝不能**包含在 `<pre>` 所定义的块里。

### 6. 计算机代码标签

`<em>` `<strong>` `<dfn>` `<code>` `<samp>` `<kbd>` `<var>` `<cite>` ——用 CSS 样式表来美化效果会更好。

### 7. 引用

```html
<blockquote>长引用</blockquote>
<q>短引用</q>
```

### 8. 文字方向

可以调节文字的输入方向（`bdo` 标签）。

### 9. 下划线与删除线

- `<del>` 表示在文字上打上删除线
- `<ins>` 表示在文字下方打下划线

### 10. 地址

`<address>` 表示现实生活中的地址。

### 11. 注释

```html
<!--注释-->
```

注释不会在浏览器中显示。条件注释定义只有 Internet Explorer 执行的 HTML 标签：

```html
<!--[if IE 8]>
    .... some HTML here ....
<![endif]-->
```

### 12. CSS 样式表

**外部样式表**：当样式需要被应用到很多页面时，外部样式表是理想的选择——通过更改一个文件改变整个站点外观。

```html
<head>
  <link rel="stylesheet" href="style.css">
</head>
```

**内部样式表**：当单个文件需要特别样式时，可以在 head 部分通过 `<style>` 标签定义。

```html
<head>
  <style type="text/css">
    body { background-color: #fff; }
    p { margin-left: 20px; }
  </style>
</head>
```

样式表相关标签总结：

| 标签 | 描述 |
| --- | --- |
| `<style>` | 定义样式定义 |
| `<link>` | 定义资源引用 |
| `<div>` | 定义文档中的节（块级） |
| `<span>` | 定义文档中的行内小块 |

### 13. HTML 超链接（`<a>` 标签）

`<a>` 标签代表一个锚（anchor）。`href` 属性指定链接地址：

```html
<a href="url">Link text</a>
```

**target 属性**——定义被链接文档在何处显示：

```html
<a href="http://www.w3school.com.cn/" target="_blank">Visit W3School!</a>
```

**name 属性**——创建页面中的书签（锚点）：

```html
<a name="tips">基本的注意事项 - 有用的提示</a>
<a href="#tips">有用的提示</a>
```

> 提示：可以使用 `id` 属性来替代 `name` 属性，命名锚同样有效。

### 14. 替换文本属性（Alt）

`alt` 属性用来为图像定义可替换的文本。在浏览器无法载入图像时，显示替代文本：

```html
<img src="xxx" alt="xxx">
```

### 15. 图像标签

```html
<img src="url">
```

背景图片：

```html
<body background="xxx">
```

### 16. 表格

表格由 `<table>` 标签定义。每个表格有若干行（`<tr>`），每行被分割为若干单元格（`<td>`）。表头使用 `<th>` 标签。

> 如果某个单元格是空的，浏览器可能无法显示边框。可在空单元格中添加空格占位符 `&nbsp;` 来显示边框。

### 17. 列表

- `<ul>` 无序列表
- `<ol>` 有序列表

### 18. 块元素

**块级元素**在浏览器显示时，通常会以新行来开始和结束。例子：`<h1>`、`<p>`、`<ul>`、`<table>`。

**内联元素**在显示时通常不会以新行开始。例子：`<b>`、`<td>`、`<a>`、`<img>`。

`<div>` 是块级元素，是可用于组合其他 HTML 元素的容器，没有特定含义。配合 CSS 可对大的内容块设置样式，也常用于文档布局。

`<span>` 是内联元素，可用作文本的容器，没有特定含义。配合 CSS 可为部分文本设置样式。

### 19. 计算机代码

`<kbd>`、`<samp>`、`<code>` 元素都支持固定的字母尺寸和间距。

```html
<p><kbd>File | Open...</kbd></p>

<code>var person = { firstName:"Bill", lastName:"Gates", age:50, eyeColor:"blue" }</code>
```

`<code>` 元素不保留多余的空格和折行，如需保留须在 `<pre>` 元素中包围代码。

`<var>` 元素定义数学变量。

### 20. 布局

HTML5 语义化布局标签：

| 标签 | 描述 |
| --- | --- |
| `<header>` | 定义文档或节的页眉 |
| `<nav>` | 定义导航链接的容器 |
| `<section>` | 定义文档中的节 |
| `<article>` | 定义独立的自包含文章 |
| `<aside>` | 定义内容之外的内容（侧栏） |
| `<footer>` | 定义文档或节的页脚 |
| `<details>` | 定义额外的细节 |
| `<summary>` | 定义 details 元素的标题 |

### 21. 框架

`<frame>` 与 `<frameset>` 可以用来调节网页的框架。

### 22. 背景

CSS 样式表可调节背景。

> 注意：脚本（script）、web 服务器、URL、实体、路径、头部都是必需元素。
