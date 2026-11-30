<script setup lang="ts">
import { RouterView } from 'vue-router'
import ExitGuard from '@/components/ExitGuard.vue'
import { useTheme } from '@/composables/useTheme'

useTheme()
</script>

<template>
  <RouterView />
  <ExitGuard />
</template>
