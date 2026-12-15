import { localizedPages } from './routesPlugin';
import { defineConfig } from 'vitest/config';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';

export default defineConfig({
  base: './',
  plugins: [react(), tailwindcss(), localizedPages()],
  test: {
    environment: 'jsdom',
    setupFiles: './src/testSetup.ts',
    globals: true,
  },
});
