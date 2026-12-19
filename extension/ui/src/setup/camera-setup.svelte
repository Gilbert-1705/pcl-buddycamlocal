<!--
  Camera setup: fills in camera.conf for the SD card of a camera running
  pcl-buddycamlocal, checked by the same rules the firmware uses.

  Everything happens in this browser tab. Nothing typed here is sent to the
  server or kept anywhere: closing the page forgets it, the Wi-Fi password
  included. A settings pane takes no props, so the pane names itself.
-->
<script lang="ts">
  import {
    Button,
    Checkbox,
    CodeBlock,
    CopyField,
    Input,
    PasswordInput,
    SettingsPane,
    SettingsRow,
  } from '@prusa/connect-ui/primitives';

  import {
    check,
    defaults,
    DEFAULT_NTP,
    newPassword,
    pclUrlFrom,
    pictureAddress,
    render,
    sizes,
    timezones,
    type CameraSettings,
  } from '../conf';
  import { heldHost } from '../host';

  const t = heldHost().t;

  let s = $state<CameraSettings>({
    ...defaults(),
    still_password: newPassword(),
    // This page comes from Connect Local, so its address is the usual answer.
    pcl_url: pclUrlFrom(window.location.origin),
  });
  let reports = $state(s.pcl_url !== '');
  const host = $derived(s.pcl_url.replace(/^https:\/\//, '').replace(/\/$/, ''));
  const pinCommand = $derived(
    `openssl s_client -connect ${host.includes(':') ? host : `${host}:443`} </dev/null 2>/dev/null | openssl x509 -noout -fingerprint -sha256`,
  );
  let address = $state('');

  const problems = $derived(check(s));
  const file = $derived(render(s));
  const size = $derived(`${s.width}x${s.height}`);
  const pictureUrl = $derived(pictureAddress(s, address.trim() || s.hostname));

  const text = (e: Event): string => (e.currentTarget as HTMLInputElement).value;
  const whole = (e: Event): number => {
    const v = text(e).trim();
    return /^-?[0-9]+$/.test(v) ? Number(v) : NaN;
  };
  // A field shows its problem once it was changed, not on an empty start.
  let touched = $state<Partial<Record<keyof CameraSettings, true>>>({});
  const err = (key: keyof CameraSettings): string | undefined =>
    touched[key] && problems[key] ? t(problems[key]) : undefined;
  const set = <K extends keyof CameraSettings>(key: K, value: CameraSettings[K]): void => {
    touched[key] = true;
    s[key] = value;
  };

  const setSize = (e: Event): void => {
    const [w, h] = text(e).split('x').map(Number);
    s.width = w!;
    s.height = h!;
  };

  const select =
    'h-control-height rounded-md border border-input bg-background px-3 text-body focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-ring';
</script>

{#snippet problem(key: keyof CameraSettings)}
  {#if err(key)}
    <span id={`${key}-error`} class="text-caption text-destructive" role="alert">{err(key)}</span>
  {/if}
{/snippet}

<SettingsPane title={t('setup.title')} description={t('setup.description')} edged>
  <div class="flex max-w-3xl flex-col gap-section-gap p-panel-padding-mobile @lg/pane:p-panel-padding">
    <p class="text-body text-muted-foreground">{t('setup.privacy')}</p>

    <h3 class="border-t border-border pt-4 text-body font-semibold">{t('section.network')}</h3>

    <SettingsRow id="hostname" label={t('hostname.label')} description={t('hostname.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <Input
            aria-labelledby="hostname-label"
            aria-invalid={!!err('hostname')}
            autocomplete="off"
            spellcheck="false"
            value={s.hostname}
            oninput={(e) => set('hostname', text(e))}
          />
          {@render problem('hostname')}
        </div>
      {/snippet}
    </SettingsRow>

    <SettingsRow id="wifi_ssid" label={t('ssid.label')} description={t('ssid.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <Input
            aria-labelledby="wifi_ssid-label"
            aria-invalid={!!err('wifi_ssid')}
            autocomplete="off"
            spellcheck="false"
            value={s.wifi_ssid}
            oninput={(e) => set('wifi_ssid', text(e))}
          />
          {@render problem('wifi_ssid')}
        </div>
      {/snippet}
    </SettingsRow>

    <SettingsRow id="wifi_psk" label={t('psk.label')} description={t('psk.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <PasswordInput
            label={t('psk.label')}
            aria-labelledby="wifi_psk-label"
            aria-invalid={!!err('wifi_psk')}
            autocomplete="off"
            value={s.wifi_psk}
            oninput={(e) => set('wifi_psk', text(e))}
          />
          {@render problem('wifi_psk')}
        </div>
      {/snippet}
    </SettingsRow>

    <SettingsRow id="ip_mode" label={t('static.label')} description={t('static.help')} layout="switch">
      {#snippet control()}
        <Checkbox
          aria-labelledby="ip_mode-label"
          checked={s.ip_mode === 'static'}
          onCheckedChange={(v) => (s.ip_mode = v ? 'static' : 'dhcp')}
        />
      {/snippet}
    </SettingsRow>

    {#if s.ip_mode === 'static'}
      {#each ['static_ip', 'static_netmask', 'static_gateway', 'static_dns'] as const as key (key)}
        <SettingsRow id={key} label={t(`${key}.label`)}>
          {#snippet control()}
            <div class="flex flex-col gap-1">
              <Input
                aria-labelledby={`${key}-label`}
                aria-invalid={!!err(key)}
                inputmode="decimal"
                autocomplete="off"
                placeholder="192.0.2.20"
                value={s[key]}
                oninput={(e) => set(key, text(e).trim())}
              />
              {@render problem(key)}
            </div>
          {/snippet}
        </SettingsRow>
      {/each}
    {/if}

    <SettingsRow id="lan_only" label={t('lanOnly.label')} description={t('lanOnly.help')} layout="switch">
      {#snippet control()}
        <Checkbox aria-labelledby="lan_only-label" bind:checked={s.lan_only} />
      {/snippet}
    </SettingsRow>

    <SettingsRow id="ntp_server" label={t('ntp.label')} description={t('ntp.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <Input
            aria-labelledby="ntp_server-label"
            aria-invalid={!!err('ntp_server')}
            autocomplete="off"
            spellcheck="false"
            value={s.ntp_server}
            oninput={(e) => set('ntp_server', text(e).trim())}
          />
          {@render problem('ntp_server')}
        </div>
      {/snippet}
    </SettingsRow>

    {#if s.ntp_server === DEFAULT_NTP}
      <SettingsRow id="ntp_ok" label={t('ntpOk.label')} description={t('ntpOk.help', { server: DEFAULT_NTP })} layout="switch">
        {#snippet control()}
          <Checkbox aria-labelledby="ntp_ok-label" aria-invalid={!!problems.ntp_ok} bind:checked={s.ntp_ok} />
        {/snippet}
      </SettingsRow>
      {#if problems.ntp_ok}
        <!-- Always shown: the box is a step to take, not a mistake. -->
        <p id="ntp_ok-error" class="-mt-3 text-caption text-muted-foreground">{t(problems.ntp_ok)}</p>
      {/if}
    {:else if !s.ntp_server}
      <p class="-mt-3 text-caption text-muted-foreground">{t('ntp.none')}</p>
    {/if}

    <SettingsRow id="timezone" label={t('timezone.label')} description={t('timezone.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <select
            class={select}
            aria-labelledby="timezone-label"
            value={timezones.some(([v]) => v === s.timezone) ? s.timezone : ''}
            onchange={(e) => {
              const v = text(e);
              if (v) s.timezone = v;
            }}
          >
            {#each timezones as [value, name] (value)}
              <option {value}>{name}</option>
            {/each}
            <option value="">{t('timezone.other')}</option>
          </select>
          <Input
            aria-label={t('timezone.label')}
            aria-invalid={!!err('timezone')}
            spellcheck="false"
            value={s.timezone}
            oninput={(e) => set('timezone', text(e).trim())}
          />
          {@render problem('timezone')}
        </div>
      {/snippet}
    </SettingsRow>

    <h3 class="border-t border-border pt-4 text-body font-semibold">{t('section.pictures')}</h3>

    <SettingsRow id="still_user" label={t('user.label')} description={t('user.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <Input
            aria-labelledby="still_user-label"
            aria-invalid={!!err('still_user')}
            autocomplete="off"
            spellcheck="false"
            value={s.still_user}
            oninput={(e) => set('still_user', text(e))}
          />
          {@render problem('still_user')}
        </div>
      {/snippet}
    </SettingsRow>

    <SettingsRow id="still_password" label={t('password.label')} description={t('password.help')}>
      {#snippet control()}
        <div class="flex flex-col gap-1">
          <div class="flex gap-2">
            <PasswordInput
              label={t('password.label')}
              aria-labelledby="still_password-label"
              aria-invalid={!!err('still_password')}
              autocomplete="new-password"
              value={s.still_password}
              oninput={(e) => set('still_password', text(e))}
            />
            <Button variant="secondary" onclick={() => (s.still_password = newPassword())}>
              {t('password.new')}
            </Button>
          </div>
          {@render problem('still_password')}
        </div>
      {/snippet}
    </SettingsRow>

    <SettingsRow id="size" label={t('size.label')}>
      {#snippet control()}
        <select class={select} aria-labelledby="size-label" value={size} onchange={setSize}>
          {#each sizes as [w, h] (`${w}x${h}`)}
            <option value={`${w}x${h}`}>{w} × {h}</option>
          {/each}
        </select>
      {/snippet}
    </SettingsRow>

    <SettingsRow id="flip" label={t('flip.label')}>
      {#snippet control()}
        <select
          class={select}
          aria-labelledby="flip-label"
          value={String(s.flip)}
          onchange={(e) => (s.flip = Number(text(e)))}
        >
          {#each [0, 1, 2, 3] as v (v)}
            <option value={String(v)}>{t(`flip.${v}`)}</option>
          {/each}
        </select>
      {/snippet}
    </SettingsRow>

    {#each [['still_quality', 'quality'], ['still_port', 'port'], ['still_min_interval_ms', 'interval'], ['still_max_clients', 'clients']] as const as [key, name] (key)}
      <SettingsRow id={key} label={t(`${name}.label`)} description={t(`${name}.help`)}>
        {#snippet control()}
          <div class="flex flex-col gap-1">
            <Input
              aria-labelledby={`${key}-label`}
              aria-invalid={!!err(key)}
              inputmode="numeric"
              value={String(s[key])}
              oninput={(e) => set(key, whole(e))}
            />
            {@render problem(key)}
          </div>
        {/snippet}
      </SettingsRow>
    {/each}

    <h3 class="border-t border-border pt-4 text-body font-semibold">{t('section.board')}</h3>

    <SettingsRow id="ircut" label={t('ircut.label')} description={t('ircut.help')} layout="switch">
      {#snippet control()}
        <Checkbox aria-labelledby="ircut-label" bind:checked={s.ircut} />
      {/snippet}
    </SettingsRow>
    <SettingsRow id="led" label={t('led.label')} description={t('led.help')} layout="switch">
      {#snippet control()}
        <Checkbox aria-labelledby="led-label" bind:checked={s.led} />
      {/snippet}
    </SettingsRow>

    <h3 class="border-t border-border pt-4 text-body font-semibold">{t('section.pcl')}</h3>

    <SettingsRow id="pcl_on" label={t('pcl.on.label')} description={t('pcl.on.help')} layout="switch">
      {#snippet control()}
        <Checkbox
          aria-labelledby="pcl_on-label"
          checked={reports}
          onCheckedChange={(on: boolean) => {
            reports = on;
            s.pcl_url = on ? s.pcl_url || pclUrlFrom(window.location.origin) : '';
          }}
        />
      {/snippet}
    </SettingsRow>
    {#if reports}
      <SettingsRow id="pcl_url" label={t('pcl.url.label')} description={t('pcl.url.help')}>
        {#snippet control()}
          <div class="flex flex-col gap-1">
            <Input
              aria-labelledby="pcl_url-label"
              aria-invalid={!!err('pcl_url')}
              autocomplete="off"
              spellcheck="false"
              inputmode="url"
              value={s.pcl_url}
              oninput={(e) => set('pcl_url', text(e).trim())}
            />
            {@render problem('pcl_url')}
          </div>
        {/snippet}
      </SettingsRow>
      <SettingsRow id="pcl_trust" label={t('pcl.trust.label')} description={t('pcl.trust.help')}>
        {#snippet control()}
          <select
            class={select}
            aria-labelledby="pcl_trust-label"
            value={s.pcl_trust}
            onchange={(e) => (s.pcl_trust = text(e) === 'ca' ? 'ca' : 'pin')}
          >
            <option value="pin">{t('pcl.trust.pin')}</option>
            <option value="ca">{t('pcl.trust.ca')}</option>
          </select>
        {/snippet}
      </SettingsRow>
      {#if s.pcl_trust === 'pin'}
        <SettingsRow id="pcl_pin" label={t('pcl.pin.label')} description={t('pcl.pin.help')}>
          {#snippet control()}
            <div class="flex flex-col gap-1">
              <Input
                aria-labelledby="pcl_pin-label"
                aria-invalid={!!err('pcl_pin')}
                autocomplete="off"
                spellcheck="false"
                value={s.pcl_pin}
                oninput={(e) => set('pcl_pin', text(e).trim())}
              />
              {#if err('pcl_pin')}
                {@render problem('pcl_pin')}
              {:else if problems.pcl_pin}
                <!-- Shown before any typing: the file waits for it. -->
                <span class="text-caption text-muted-foreground">{t(problems.pcl_pin)}</span>
              {/if}
            </div>
          {/snippet}
        </SettingsRow>
        <CopyField label={t('pcl.pin.command')} value={pinCommand} />
        <p class="text-caption text-muted-foreground">{t('pcl.pin.note')}</p>
      {:else}
        <p class="text-caption text-muted-foreground">{t('pcl.trust.caNote')}</p>
      {/if}
    {/if}

    <h3 class="border-t border-border pt-4 text-body font-semibold">{t('section.result')}</h3>

    {#if file}
      <p class="text-body text-muted-foreground">{t('result.howto')}</p>
      <CodeBlock label="camera.conf" value={file} download="camera.conf" heightClass="h-72" />

      <SettingsRow id="address" label={t('address.label')} description={t('address.help')}>
        {#snippet control()}
          <Input
            aria-labelledby="address-label"
            autocomplete="off"
            spellcheck="false"
            placeholder={s.hostname}
            value={address}
            oninput={(e) => (address = text(e))}
          />
        {/snippet}
      </SettingsRow>
      <CopyField label={t('result.url')} value={pictureUrl} />
      <p class="text-caption text-muted-foreground">{t('result.urlHelp')}</p>
    {:else}
      <p class="text-body text-destructive" role="status">{t('result.invalid')}</p>
    {/if}
  </div>
</SettingsPane>
