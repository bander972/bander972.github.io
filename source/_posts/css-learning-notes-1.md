---
title: CSS 学习记录（上）
date: 2019-11-09 14:00:00
author: 矢量薄荷
categories:
  - 学习
  - 编程
  - 前端
tags:
  - CSS
  - 基础
description: CSS 基础学习笔记，涵盖背景、文本、字体等核心属性。
---

> 本文为历史文章迁移，原作者 Brain Zhang，原发布于 2019-11-09。

## 1. 背景

### background-color

```css
p { background-color: gray; padding: 20px; }
```

背景设置为灰色，增加一些内边距。可以为所有元素设置背景色，包括 `body` 等大元素一直到 `em` 和 `a` 等行内元素。

> `background-color` 不可简写为 `bg`，此为所有含 bg 的属性（如 `background-image`）的一大原则。

### background-image

定义背景使用的图片，可以附加给段落甚至行内元素。`background-repeat` 的值：

- `repeat-y`：竖直铺
- `repeat-x`：水平铺
- `no-repeat`：不允许平铺

```css
p {
  background-image: url(stars.gif);
  background-repeat: repeat-y;
}
```

### background-position

改变图像在背景中的位置：

```css
body {
  background-image: url('/i/eg_bg_03.gif');
  background-repeat: no-repeat;
  background-position: center;
}
```

提供值有很多方法：

**关键字**：`top`、`bottom`、`left`、`right`、`center`。通常成对出现，如果只出现一个关键字则另一个默认为 `center`。

| 单一关键字 | 等价关键字 |
| --- | --- |
| center | center center |
| top | top center 或 center top |
| bottom | bottom center 或 center bottom |
| right | right center 或 center right |
| left | left center 或 center left |

**百分数值**：图像中描述为 50% 50% 的点与元素中描述为 50% 50% 的点对齐。

```css
body {
  background-image: url('/i/eg_bg_03.gif');
  background-repeat: no-repeat;
  background-position: 50% 50%;
}
```

`0% 0%` = 左上角对齐；`100% 100%` = 右下角对齐。如果只提供一个百分数值，用作水平值，垂直值假设为 50%。

```css
background-position: 66% 33%;  /* 水平 2/3、垂直 1/3 */
```

默认值是 `0% 0%`，功能上相当于 `top left`。

**长度值**：解释的是元素内边距区左上角的偏移。

```css
background-position: 50px 100px;  /* 右移50px、下移100px */
```

> 百分数值与长度值不同：百分数是中心点对齐，长度值是左上角偏移。

### background-attachment

防止背景图像随文档滚动：

```css
body {
  background-image: url(/i/eg_bg_02.gif);
  background-repeat: no-repeat;
  background-attachment: fixed;
}
```

`fixed` 使图像相对于可视区固定，不受滚动影响。

## 2. CSS 文本属性

CSS 文本属性定义文本的外观——改变颜色、字符间距、对齐、装饰、缩进等。

### text-indent（缩进）

段落第一行缩进：

```css
p { text-indent: 5em; }
```

- 可为所有**块级元素**应用，无法应用于行内元素和替换元素
- **负值**可实现"悬挂缩进"：

```css
p { text-indent: -5em; padding-left: 5em; }
```

- **百分比值**：相对于缩进元素父元素的宽度
- **继承**：子元素会继承父元素的 `text-indent` 值

### text-align（水平对齐）

值 `left`、`right`、`center` 会导致文本分别左对齐、右对齐、居中。西方语言默认 `left`。

`justify`（两端对齐）：文本行左右两端都放在父元素内边界上，调整单词和字母间距使各行长度相等。

> `text-align:center` 与 `<center>` 不同：`text-align` 只影响内部内容对齐，不控制元素本身位置。

### word-spacing（字间隔）

改变单词之间的标准间隔。默认 `normal` 等同于 `0`。接受正/负长度值。

```css
p.spread { word-spacing: 30px; }
p.tight { word-spacing: -0.5em; }
```

### letter-spacing（字母间隔）

修改字符或字母之间的间隔，默认 `normal`（等同 `0`）。

```css
h1 { letter-spacing: -0.5em; }
h4 { letter-spacing: 20px; }
```

### text-transform（字符转换）

4 个值：`none`、`uppercase`、`lowercase`、`capitalize`。

```css
h1 { text-transform: uppercase; }
```

好处：只需一个规则，无需逐个修改元素内容；日后切换回原大小写更容易。

### text-decoration（文本装饰）

5 个值：`none`、`underline`、`overline`、`line-through`、`blink`。

去掉超链接下划线：

```css
a { text-decoration: none; }
```

> 如果两个不同装饰与同一元素匹配，胜出规则的值会**完全取代**另一个值，而非累积。

### white-space（空白符处理）

| 值 | 空白符 | 换行符 | 自动换行 |
| --- | --- | --- | --- |
| pre-line | 合并 | 保留 | 允许 |
| normal | 合并 | 忽略 | 允许 |
| nowrap | 合并 | 忽略 | 不允许 |
| pre | 保留 | 保留 | 不允许 |
| pre-wrap | 保留 | 保留 | 允许 |

### direction（文本方向）

值：`ltr`（从左到右，默认）、`rtl`（从右到左）。

影响块级元素文本书写方向、表列布局方向等。对于行内元素，只有 `unicode-bidi` 设为 `embed` 或 `bidi-override` 时才应用。

## 3. CSS 字体属性

CSS 字体属性定义字体系列、大小、加粗、风格和变形。

### font-family（字体系列）

两种字体系列：
- **通用字体系列**：拥有相似外观的字体组合（如 Serif、Sans-serif）
- **特定字体系列**：具体的字体系列（如 Times、Courier）

5 种通用字体系列：Serif、Sans-serif、Monospace、Cursive、Fantasy。

```css
body { font-family: sans-serif; }
h1 { font-family: Georgia, serif; }
p { font-family: Times, TimesNR, 'New Century Schoolbook', Georgia, 'New York', serif; }
```

> 建议在所有 `font-family` 规则中都提供一个通用字体系列作为后备。
> 字体名含空格或特殊符号时需加引号。

### font-style（字体风格）

3 个值：`normal`（正常）、`italic`（斜体）、`oblique`（倾斜）。

`italic` 是对字母结构有改动的斜体，`oblique` 是正常文本的倾斜版本。在浏览器中通常看上去一样。

```css
p.normal { font-style: normal; }
p.italic { font-style: italic; }
p.oblique { font-style: oblique; }
```

### font-variant（字体变形）

设定小型大写字母：

```css
p { font-variant: small-caps; }
```

### font-weight（字体加粗）

关键字 `100`~`900` 指定 9 级加粗度。`400` 等价于 `normal`，`700` 等价于 `bold`。`bolder`/`lighter` 相对继承值调整。

```css
p.normal { font-weight: normal; }
p.thick { font-weight: bold; }
p.thicker { font-weight: 900; }
```

### font-size（字体大小）

绝对值（如 `60px`）控制精确，但不利于可用性；相对值（如 `em`、百分比）允许用户调整。

> 未规定字体大小时，普通文本默认 16 像素（16px = 1em）。

**用像素设置**：

```css
h1 { font-size: 60px; }
h2 { font-size: 40px; }
p { font-size: 14px; }
```

**用 em 设置**（W3C 推荐）：`pixels / 16 = em`

```css
h1 { font-size: 3.75em; }   /* 60px/16 */
h2 { font-size: 2.5em; }    /* 40px/16 */
p { font-size: 0.875em; }   /* 14px/16 */
```

**结合百分比和 em**（所有浏览器均有效）：

```css
body { font-size: 100%; }
h1 { font-size: 3.75em; }
h2 { font-size: 2.5em; }
p { font-size: 0.875em; }
```

这样在所有浏览器中显示相同的文本大小，并允许缩放。
