<script setup lang="ts">
import { onMounted, ref } from 'vue';

import ServiceZigbee from '@/components/service/ServiceZigbee.vue';
import { useLocale } from '@/composables/useLocale';

defineOptions({ name: 'HomePage' });

const { $t } = useLocale();
const show = ref(false);

onMounted(() => {
  setTimeout(() => {
    show.value = true;
  }, 100);
});
</script>

<template>
  <div>
    <div class="mb-6 flex items-center justify-between">
      <h1>{{ $t('zigbee.title') }}</h1>
    </div>

    <ServiceZigbee v-if="show" />
  </div>
</template>
