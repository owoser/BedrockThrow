<script setup lang="ts">
import { withBase } from 'vitepress'
import data from '../../../data/properties.json'

const kinds = [
  { name: '破片', kind: 'frag', color: 'amber', note: '距离、掩体与护甲' },
  { name: '烟雾', kind: 'smoke', color: 'sky', note: '场景粒子与遮挡查询' },
  { name: '闪光', kind: 'flash', color: 'violet', note: '朝向、遮挡与耳鸣' },
  { name: '燃烧', kind: 'bottle', color: 'rose', note: '贴地燃烧与顶面滴落' }
]
</script>

<template>
  <section class="bt-home-section">
    <div class="bt-stat-strip">
      <div class="bt-stat">
        <strong>{{ data.stats.properties }}</strong>
        <span>实装规则字段</span>
      </div>
      <div class="bt-stat">
        <strong>{{ data.stats.modules }}</strong>
        <span>属性模块</span>
      </div>
      <div class="bt-stat">
        <strong>64</strong>
        <span>物品注册上限</span>
      </div>
      <div class="bt-stat">
        <strong>v{{ data.version }}</strong>
        <span>当前仓库版本</span>
      </div>
    </div>

    <div class="bt-feature-grid">
      <article class="bt-card bt-card-wide">
        <div class="bt-eyebrow">DATA DRIVEN</div>
        <h3>从注册表生成菜单与属性编辑</h3>
        <p>每个投掷物由 Throw Pack 描述。Alt+B 原生面板读取 <code>Catalog</code>，按包分组搜索、按 <code>kind</code> 映射模块，再以字段元数据生成滑块、开关、数字输入和枚举控件。</p>
        <a class="bt-inline-link" :href="withBase('/reference/properties.html')">查看真实属性表 →</a>
      </article>
      <article class="bt-card">
        <div class="bt-eyebrow">THROW PACK</div>
        <h3>定义、继承与覆盖</h3>
        <p>使用 JSON 声明物品、规则、效果与显示资源，通过 <code>extends</code> 复用内置四件道具。</p>
        <a class="bt-inline-link" :href="withBase('/development/tutorial-first-pack.html')">跟着教程做一个蓝色烟雾弹 →</a>
      </article>
      <article class="bt-card">
        <div class="bt-eyebrow">DUAL SIDE</div>
        <h3>本地世界与独立服</h3>
        <p>权威端负责库存、伤害、碰撞和持久化；客户端只发送动作、消费快照并保留本机表现偏好。</p>
        <a class="bt-inline-link" :href="withBase('/guide/install.html')">客户端与服主安装 →</a>
      </article>
    </div>

    <div class="bt-kinds">
      <div v-for="item in kinds" :key="item.kind" class="bt-kind" :data-kind="item.kind">
        <span :class="`bt-kind-dot ${item.color}`"></span>
        <div>
          <strong>{{ item.name }}</strong>
          <small>{{ item.note }}</small>
        </div>
        <code>{{ item.kind }}</code>
      </div>
    </div>
  </section>
</template>