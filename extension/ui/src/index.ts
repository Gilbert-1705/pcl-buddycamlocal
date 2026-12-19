// The bundle's entry: one settings tab, the camera setup.
import { defineModule } from '@prusa/connect-ui/slots';

import { holdHost } from './host';
import CameraSetup from './setup/camera-setup.svelte';
import './styles.css';

export default defineModule((host) => {
  holdHost(host);
  // Held to `contributes` in module.yaml.
  host.register.settings('setup', CameraSetup);
});
