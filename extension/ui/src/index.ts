// The bundle's entry: two settings tabs, the cameras and the camera setup.
import { defineModule } from '@prusa/connect-ui/slots';

import Cameras from './cameras/cameras.svelte';
import { holdHost } from './host';
import CameraSetup from './setup/camera-setup.svelte';
import './styles.css';

export default defineModule((host) => {
  holdHost(host);
  // Held to `contributes` in module.yaml.
  host.register.settings('cameras', Cameras);
  host.register.settings('setup', CameraSetup);
});
