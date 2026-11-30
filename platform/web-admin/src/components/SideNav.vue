<script setup>
import { computed } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import { overviewIcon, mapIcon, missionIcon, eventsIcon, devicesIcon, analyticsIcon, cameraIcon, communicationIcon, personnelIcon } from '../assets/icons/rescue/index.js'
const { view, navItems, openEvents, message, demoMode } = useRescue()
const navIcons = { overview: overviewIcon, screen: mapIcon, mission: missionIcon, events: eventsIcon, devices: devicesIcon, components: devicesIcon, dataviz: analyticsIcon, camera: cameraIcon, comm: communicationIcon, calls: communicationIcon, 'ai-records': analyticsIcon, accounts: personnelIcon }
const demoVersion = typeof window !== 'undefined'
  ? new URLSearchParams(window.location.search).get('version') || 'team-primary-final-gis-v3.1-places-camera-20261003'
  : 'team-primary-final-gis-v3.1-places-camera-20261003'
const demoVersionLabel = computed(() => demoVersion.includes('brief-demo') ? '事件简报 · 演示 · 2026-09-23' : demoVersion)
defineEmits(['logout'])
</script>

<template>
  <aside class="sidenav">
    <div class="brand"><b>炬航</b><span>救援指挥中心</span></div>
    <nav>
      <button v-for="item in navItems" :key="item.key" :aria-label="item.label" :class="{ active: view === item.key }" @click="view = item.key">
        <img class="nav-icon" :src="navIcons[item.key]" alt=""><span class="nav-label">{{ item.label }}</span><em v-if="item.key === 'events' && openEvents.length" class="nav-dot">{{ openEvents.length }}</em>
      </button>
    </nav>
    <div v-if="demoMode" class="demo-tag" role="status" :title="demoVersion"><strong>演示数据</strong><small>{{ demoVersionLabel }}</small></div>
    <div class="conn"><span :class="message.startsWith('已连接') ? 'dot-ok' : 'dot-bad'"></span><small>{{ message }}</small></div>
    <button class="logout-btn" type="button" aria-label="退出登录" @click="$emit('logout')"><span class="logout-long">退出登录</span><span class="logout-short" aria-hidden="true">退出</span></button>
  </aside>
</template>

<style scoped>
/* Keep all navigation + logout reachable on laptop-height displays. */
@media(min-width:900px) and (max-height:800px){
  .sidenav{min-height:0;max-height:100dvh;padding:10px!important}
  .sidenav .brand{margin-bottom:7px;padding-bottom:9px}
  .sidenav nav{min-height:0;overflow-y:auto;flex-shrink:1;gap:2px}
  .sidenav nav button{min-height:34px;flex-shrink:0;padding:5px 9px;font-size:13px}
  .sidenav .conn{padding:7px 8px;flex-shrink:0}
  .sidenav .logout-btn{margin-top:5px;padding:7px;flex-shrink:0}
  .sidenav .demo-tag{margin:6px 0;padding:6px 8px;flex-shrink:0}
}
</style>
