'use strict';

// 为 /categories/ 和 /tags/ 生成索引页（列出全部分类/标签 + 文章数 + 跳转链接）
// 主题只生成了单个分类/标签页（/categories/前端/），缺少汇总索引页，导致导航 404。
// 这里用 page 布局渲染，复用主题文章样式。

hexo.extend.generator.register('categories-tags-index', function (locals) {
  const url_for = hexo.extend.helper.get('url_for').bind(this);

  function escapeHtml(s) {
    return String(s)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  // ---- 分类索引页 ----
  const categories = locals.categories.toArray()
    .sort((a, b) => b.posts.length - a.posts.length || a.name.localeCompare(b.name, 'zh'));

  let catHtml = '';
  catHtml += '<div class="taxonomy-index" style="display:flex;flex-wrap:wrap;gap:12px;margin:16px 0;">';
  for (const cat of categories) {
    const href = url_for(cat.path);
    const count = cat.posts.length;
    catHtml += '<a class="category-card" href="' + href + '" '
      + 'style="display:flex;flex-direction:column;align-items:center;justify-content:center;'
      + 'min-width:120px;padding:20px 24px;border-radius:14px;text-decoration:none;'
      + 'background:var(--card-bg,#f7f9fb);border:1px solid var(--border,#e5e9eb);'
      + 'transition:all .25s;box-shadow:0 2px 8px rgba(0,0,0,.04);">'
      + '<span style="font-size:18px;font-weight:600;color:var(--color-link,#c7224a);">'
      + escapeHtml(cat.name) + '</span>'
      + '<span style="margin-top:6px;font-size:13px;color:var(--meta,#999);">'
      + count + ' 篇</span></a>';
  }
  catHtml += '</div>';
  catHtml += '<p style="color:var(--meta,#999);margin-top:8px;font-size:14px;">'
    + '共 ' + categories.length + ' 个分类。点击任意卡片查看该分类下的全部文章。</p>';

  // ---- 标签索引页 ----
  const tags = locals.tags.toArray()
    .sort((a, b) => b.posts.length - a.posts.length || a.name.localeCompare(b.name, 'zh'));

  let tagHtml = '';
  tagHtml += '<div class="tag-cloud" style="display:flex;flex-wrap:wrap;gap:10px;margin:16px 0;">';
  for (const tag of tags) {
    const href = url_for(tag.path);
    const count = tag.posts.length;
    // 按文章数缩放字号
    const size = Math.min(24, 13 + Math.floor(count / 2));
    tagHtml += '<a class="tag-cloud-link" href="' + href + '" '
      + 'style="display:inline-block;padding:6px 14px;border-radius:20px;font-size:' + size + 'px;'
      + 'text-decoration:none;color:var(--color-link,#c7224a);'
      + 'background:var(--tag-bg,#eef3f6);border:1px solid var(--border,#e5e9eb);'
      + 'transition:all .2s;">'
      + escapeHtml(tag.name)
      + ' <sup style="font-size:.7em;opacity:.7;">' + count + '</sup></a>';
  }
  tagHtml += '</div>';
  tagHtml += '<p style="color:var(--meta,#999);margin-top:8px;font-size:14px;">'
    + '共 ' + tags.length + ' 个标签。字号越大 = 文章越多。</p>';

  return [
    {
      path: 'categories/index.html',
      layout: ['page'],
      data: {
        title: '全部分类',
        date: new Date(),
        slug: 'categories-index',
        content: catHtml
      }
    },
    {
      path: 'tags/index.html',
      layout: ['page'],
      data: {
        title: '全部标签',
        date: new Date(),
        slug: 'tags-index',
        content: tagHtml
      }
    }
  ];
});
