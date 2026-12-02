<script setup lang="ts">
import { RouterView, useRoute } from 'vue-router'
import { workspaceKey } from '@/router'
import ExitGuard from '@/components/ExitGuard.vue'
import { useTheme } from '@/composables/useTheme'

useTheme()
const route = useRoute()
</script>

<template>
  <RouterView :key="workspaceKey(route)" />
  <ExitGuard />
</template>
