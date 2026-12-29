<!--
  The page in the sidebar: the same cameras as the Cameras tab, one line each,
  so several are quicker to go through. An operator who does not want the
  sidebar entry switches it off under "Where it shows".
-->
<script lang="ts">
  import { Alert, AlertDescription, PageHeader } from '@prusa/connect-ui/primitives';

  import { heldHost } from '../host';
  import CameraList from './camera-list.svelte';

  const t = heldHost().t;

  let message = $state('');
  let failed = $state(false);
</script>

<div class="@container/pane flex flex-col gap-section-gap">
  <PageHeader title={t('page.title')} />
  {#if message}
    <Alert variant={failed ? 'destructive' : 'success'} aria-live="polite">
      <AlertDescription>{message}</AlertDescription>
    </Alert>
  {/if}
  <CameraList compact onsay={(text, bad) => { message = text; failed = bad; }} />
</div>
