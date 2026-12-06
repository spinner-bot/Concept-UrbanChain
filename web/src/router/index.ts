import { createRouter, createWebHashHistory, type RouteLocationNormalizedLoaded } from 'vue-router'
import { confirmLeave } from '@/composables/useSessionGuard'
import HomeView from '@/views/HomeView.vue'
import LibraryView from '@/views/LibraryView.vue'

export const router = createRouter({
  history: createWebHashHistory(),
  routes: [
    {
      path: '/',
      name: 'home',
      component: HomeView,
    },
    {
      path: '/library',
      name: 'library',
      component: LibraryView,
    },
    {
      path: '/studio',
      name: 'studio',
      component: () => import('@/views/StudioView.vue'),
    },
  ],
})

export function workspaceKey(route: Pick<RouteLocationNormalizedLoaded, 'name' | 'query'>) {
  if (route.name !== 'studio') return String(route.name ?? 'home')
  if (route.query.new === '1') return JSON.stringify(['new', route.query.name ?? ''])
  return JSON.stringify(['city', route.query.city ?? ''])
}

router.beforeEach((to, from) => {
  if (from.name === 'studio' && workspaceKey(to) !== workspaceKey(from)) {
    return confirmLeave('navigate')
  }
})
