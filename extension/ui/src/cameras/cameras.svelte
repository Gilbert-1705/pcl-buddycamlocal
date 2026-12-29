<!-- The Cameras tab under Settings, Extensions, BuddyCam Local. -->
<script lang="ts">
  import { SettingsPane } from '@prusa/connect-ui/primitives';

  import { heldHost } from '../host';
  import CameraList from './camera-list.svelte';

  const t = heldHost().t;

  let message = $state('');
  let failed = $state(false);
</script>

<SettingsPane title={t('cameras.title')} description={t('cameras.description')} edged {message} messageIsFailure={failed}>
  <CameraList onsay={(text, bad) => { message = text; failed = bad; }} />
</SettingsPane>
