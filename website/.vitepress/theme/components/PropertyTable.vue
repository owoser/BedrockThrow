<script setup lang="ts">
import { computed, ref } from 'vue'
import raw from '../../../data/properties.json'

const query = ref('')
const moduleFilter = ref('all')
const typeFilter = ref('all')

const fields = raw.fields
const modules = raw.modules
const normalized = (value: string) => value.toLocaleLowerCase('zh-CN')
const filtered = computed(() => {
  const q = normalized(query.value.trim())
  return fields.filter((field) => {
    if (moduleFilter.value !== 'all' && field.module !== moduleFilter.value) return false
    if (typeFilter.value === 'toggle' && !field.toggle) return false
    if (typeFilter.value === 'number' && field.toggle) return false
    if (!q) return true
    return normalized(`${field.title} ${field.key} ${field.moduleLabel} ${field.options.join(' ')}`).includes(q)
  })
})

function fmt(value: number) {
  return Number.isInteger(value) ? String(value) : value.toFixed(3).replace(/0+$/, '').replace(/\.$/, '')
}
</script>

<template>
  <div class="bt-property-explorer">
    <div class="bt-property-toolbar">
      <label>
        <span>搜索属性</span>
        <input v-model="query" type="search" placeholder="名称或 Key，例如 smokeRadius" />
      </label>
      <label>
        <span>模块</span>
        <select v-model="moduleFilter">
          <option value="all">全部模块</option>
          <option v-for="module in modules" :key="module.id" :value="module.id">{{ module.label }}</option>
        </select>
      </label>
      <label>
        <span>控件</span>
        <select v-model="typeFilter">
          <option value="all">全部控件</option>
          <option value="number">滑条 / 数值 / 选择</option>
          <option value="toggle">开关</option>
        </select>
      </label>
      <div class="bt-property-count">{{ filtered.length }} / {{ fields.length }} 项</div>
    </div>

    <div class="bt-property-table-wrap">
      <table class="bt-property-table">
        <thead>
          <tr>
            <th>模块</th>
            <th>显示名称</th>
            <th>JSON Key</th>
            <th>默认</th>
            <th>范围 / 步长</th>
            <th>控件</th>
          </tr>
        </thead>
        <tbody>
          <tr v-for="field in filtered" :key="field.key">
            <td data-label="模块"><span class="bt-module-badge">{{ field.module }}</span></td>
            <td data-label="显示名称"><strong>{{ field.title }}</strong></td>
            <td data-label="JSON Key"><code>{{ field.key }}</code></td>
            <td data-label="默认"><code>{{ fmt(field.initial) }}</code></td>
            <td data-label="范围 / 步长">
              <template v-if="field.toggle">0 – 1</template>
              <template v-else>{{ fmt(field.min) }} – {{ fmt(field.max) }} <small>/ {{ fmt(field.step) }}</small></template>
            </td>
            <td data-label="控件">
              <span v-if="field.toggle" class="bt-control-pill toggle">开关</span>
              <span v-else-if="field.choice" class="bt-control-pill choice">枚举 · {{ field.options.join(' / ') }}</span>
              <span v-else class="bt-control-pill slider">滑条 + 数字输入</span>
            </td>
          </tr>
          <tr v-if="!filtered.length">
            <td colspan="6" class="bt-empty">没有匹配的属性。请清空搜索或切换筛选条件。</td>
          </tr>
        </tbody>
      </table>
    </div>
    <p class="bt-source-note">数据由 <code>website/scripts/generate-data.mjs</code> 直接解析 <code>src-common/config/Rules.h</code> 生成，最后同步版本：<code>{{ raw.version }}</code>。</p>
  </div>
</template>