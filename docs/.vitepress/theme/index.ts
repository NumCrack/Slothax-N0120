import DefaultTheme from 'vitepress/theme'
import type { Theme } from 'vitepress'
import Flasher from './components/Flasher.vue'

export default {
  extends: DefaultTheme,
  enhanceApp({ app }) {
    app.component('Flasher', Flasher)
  },
} satisfies Theme
