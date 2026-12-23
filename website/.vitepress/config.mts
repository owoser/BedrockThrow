import { defineConfig } from 'vitepress'

export default defineConfig({
  lang: 'zh-CN',
  title: 'BedrockThrow',
  titleTemplate: ':title · BedrockThrow 文档',
  description: 'BedrockThrow 基岩版投掷物模组与 Throw Pack 数据包开发文档，覆盖客户端、服主、属性、模型动画、SDK、协议与排错。',
  lastUpdated: true,
  cleanUrls: false,
  head: [
    ['link', { rel: 'icon', type: 'image/svg+xml', href: '/logo.svg' }],
    ['meta', { name: 'theme-color', content: '#0d1a22' }],
    ['meta', { property: 'og:type', content: 'website' }],
    ['meta', { property: 'og:title', content: 'BedrockThrow 文档' }],
    ['meta', { property: 'og:description', content: '四种投掷物、可继承 Throw Pack、数据驱动属性编辑与双端集成指南。' }],
    ['meta', { property: 'og:image', content: '/images/control-panel.png' }],
    ['meta', { name: 'twitter:card', content: 'summary_large_image' }]
  ],
  themeConfig: {
    logo: { src: '/logo.svg', alt: 'BedrockThrow' },
    siteTitle: 'BedrockThrow',
    appearance: true,
    nav: [
      { text: '指南', link: '/guide/install', activeMatch: '/guide/' },
      { text: '开发', link: '/development/tutorial-first-pack', activeMatch: '/development/' },
      { text: '参考', link: '/reference/properties', activeMatch: '/reference/' },
      { text: 'GitHub', link: 'https://github.com/owoser/BedrockThrow' }
    ],
    sidebar: {
      '/guide/': [
        {
          text: '入门',
          items: [
            { text: '概览与兼容性', link: '/guide/' },
            { text: '客户端与服主安装', link: '/guide/install' },
            { text: '玩法与操作', link: '/guide/play' },
            { text: 'Throw Pack 入门', link: '/guide/packs' }
          ]
        },
        {
          text: '运行与支持',
          items: [
            { text: '命令与权限', link: '/guide/commands' },
            { text: '调试与日志', link: '/guide/debug' },
            { text: '覆盖与优先级', link: '/reference/overrides' },
            { text: '常见问题 FAQ', link: '/guide/faq' }
          ]
        }
      ],
      '/development/': [
        {
          text: '开始开发',
          items: [
            { text: '开发总览', link: '/development/' },
            { text: '第一个 Throw Pack', link: '/development/tutorial-first-pack' },
            { text: '架构与生命周期', link: '/development/architecture' },
            { text: '构建与测试', link: '/development/testing' }
          ]
        },
        {
          text: '扩展能力',
          items: [
            { text: '属性与自动控件', link: '/development/properties' },
            { text: '模型与动画工作流', link: '/development/models' },
            { text: '资源替换完整示例', link: '/development/resources' },
            { text: '客户端 C SDK', link: '/development/sdk' },
            { text: '协议与同步', link: '/development/protocol' }
          ]
        }
      ],
      '/reference/': [
        {
          text: '数据参考',
          items: [
            { text: '真实属性表', link: '/reference/properties' },
            { text: 'Throw Pack 清单', link: '/reference/packs' },
            { text: '覆盖、补丁与冲突', link: '/reference/overrides' },
            { text: '命令与权限矩阵', link: '/guide/commands' }
          ]
        },
        {
          text: '接口与发布',
          items: [
            { text: 'C SDK 函数表', link: '/reference/api' },
            { text: '网络包与版本协商', link: '/reference/protocol' },
            { text: '0.2.5 → 0.3.0 迁移', link: '/reference/migration' },
            { text: '许可与来源', link: '/reference/license' }
          ]
        }
      ]
    },
    search: {
      provider: 'local',
      options: {
        translations: {
          button: { buttonText: '搜索文档', buttonAriaLabel: '搜索文档' },
          modal: {
            noResultsText: '没有找到相关内容',
            resetButtonTitle: '清除搜索',
            footer: { selectText: '选择', navigateText: '切换', closeText: '关闭' }
          }
        }
      }
    },
    outline: { level: [2, 3], label: '本页目录' },
    docFooter: { prevLabel: '上一篇', nextLabel: '下一篇' },
    editLink: {
      pattern: 'https://github.com/owoser/BedrockThrow/edit/main/website/:path',
      text: '在 GitHub 编辑此页'
    },
    lastUpdated: { text: '最后更新', formatOptions: { dateStyle: 'medium', timeStyle: 'short' } },
    footer: {
      message: '文档以 CC BY 4.0 发布；代码与 SDK 许可见「许可与来源」。',
      copyright: 'BedrockThrow 项目'
    }
  }
})