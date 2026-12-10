import { defineConfig } from 'vitepress'

export default defineConfig({
  title: 'Slothax N0120',
  description: 'WebUSB flasher for the NumWorks N0120',
  base: '/',
  cleanUrls: true,
  head: [
    ['link', { rel: 'icon', type: 'image/png', href: '/icon.png' }],
  ],
  themeConfig: {
    logo: '/icon.png',
    socialLinks: [
      { icon: 'discord', link: 'https://discord.gg/D8dKsYvVSR' },
      { icon: 'github', link: 'https://github.com/NumCrack/Slothax-N0120' },
    ],
  },
})
