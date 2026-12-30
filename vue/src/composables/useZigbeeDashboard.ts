import { onMounted, onUnmounted } from 'vue';

import { useWebSocketStore } from '@/stores/WebSocketStore';
import { API } from '@/utils/const';
import { buildZigbeeDashboardState } from '@/utils/zigbeeDashboard';
import type { IZigbeeDashboardResponseRaw } from '@/utils/zigbeeDashboard';

const POLL_INTERVAL_MS = 1500;
const REQUEST_TIMEOUT_MS = 5000;

export const useZigbeeDashboard = () => {
  const store = useWebSocketStore();

  let timer: number | undefined;
  let inFlight = false;
  let disposed = false;

  const load = async () => {
    if (disposed || inFlight) return;
    inFlight = true;
    try {
      const response = await fetch(`${API}/zigbee/devices`, {
        cache: 'no-store',
        signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS),
      });
      if (!response.ok) return;
      const payload = (await response.json()) as IZigbeeDashboardResponseRaw;
      if (disposed || !payload || !Array.isArray(payload.devices)) return;
      store.SET_ZIGBEE_DEVICES(buildZigbeeDashboardState(payload.devices));
    } catch {
      // Bridge busy/unavailable or network error: keep the last known state.
    } finally {
      inFlight = false;
    }
  };

  onMounted(() => {
    void load();
    timer = window.setInterval(() => {
      void load();
    }, POLL_INTERVAL_MS);
  });

  onUnmounted(() => {
    disposed = true;
    if (timer !== undefined) window.clearInterval(timer);
  });
};
