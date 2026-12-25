// The bundle's entry: a page in the sidebar and two settings tabs, the cameras
// and the camera setup.
import { defineModule } from '@prusa/connect-ui/slots';

import CamerasPage from './cameras/cameras-page.svelte';
import Cameras from './cameras/cameras.svelte';
import { holdHost } from './host';
import CameraSetup from './setup/camera-setup.svelte';
import './styles.css';

export default defineModule((host) => {
  holdHost(host);
  // Held to `contributes` in module.yaml.
  host.register.page('cameras', CamerasPage);
  host.register.settings('cameras', Cameras);
  host.register.settings('setup', CameraSetup);
});
