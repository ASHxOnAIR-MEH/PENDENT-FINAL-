import type { Metadata, Viewport } from 'next';
import './style.css';

export const metadata: Metadata = {
  title: 'Ambient Memory Pendant',
  description: 'Record with your pendant, keep WAVs on your phone, and turn conversations into notes.',
  manifest: '/manifest.webmanifest',
  appleWebApp: { capable: true, title: 'Ambient Memory' },
  icons: { icon: '/icon-192.png', apple: '/icon-192.png' },
};
export const viewport: Viewport = { themeColor: '#f7f3eb' };

export default function Layout({ children }: { children: React.ReactNode }) {
  return <html lang="en"><body>{children}</body></html>;
}
