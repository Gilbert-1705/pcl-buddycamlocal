<!--
  Every camera that has talked to this module: pairing, live status,
  settings, logs and restart. The camera always asks; actions taken here
  reach it with its next report (every 10 s).

  Drawn in two places: the Cameras tab under Settings shows every camera in
  full, the page in the sidebar (compact) one line per camera that opens.
-->
<script lang="ts">
  import {
    Badge,
    Button,
    Checkbox,
    CodeBlock,
    Input,
    PasswordInput,
  } from '@prusa/connect-ui/primitives';
  import { onMount } from 'svelte';

  import {
    askLog,
    type Camera,
    forgetCamera,
    pairCamera,
    readCameras,
    Refused,
    renameCamera,
    restart,
    saveSettings,
    type Settings,
    unpairCamera,
  } from '../api';
  import { newPassword, sizes } from '../conf';
  import { copyFrom, copySources, hasCopyable } from '../copy';
  import { heldHost } from '../host';
  import Update from './update.svelte';
  import Wizard from './wizard.svelte';

  interface Props {
    compact?: boolean;
    /** What an action came to, for the frame around the list to show. */
    onsay: (text: string, failed: boolean) => void;
  }

  const { compact = false, onsay }: Props = $props();
  const host = heldHost();
  const t = host.t;

  let cameras = $state<Camera[] | undefined>(undefined);
  let updatesOn = $state(false);
  let codes = $state<Record<string, string>>({});
  let names = $state<Record<string, string>>({});
  let editing = $state('');
  type Draft = { [K in keyof Settings]: Settings[K] | undefined } & { still_password?: string | undefined };
  let draft = $state<Draft>({});
  let changePassword = $state(false);
  let copied = $state('');
  let open = $state<Record<string, boolean>>({});
  let confirm = $state('');
  let wizardOpen = $state(false);
  // With no camera yet, the assistant is the page; it stays open when the
  // first camera turns up, until it is closed.
  let opened = false;
  $effect(() => {
    if (!opened && cameras !== undefined) {
      opened = true;
      if (cameras.length === 0) wizardOpen = true;
    }
  });
  const showWizard = $derived(wizardOpen);

  const explain = (error: unknown): string => {
    if (error instanceof Refused) {
      const known = `error.${error.code}`;
      const text = t(known);
      const what = text !== known ? text : error.message;
      return error.key ? `${what} (${error.key})` : what;
    }
    return (error as Error).message ?? String(error);
  };

  const say = (text: string, bad = false): void => {
    onsay(text, bad);
  };

  const load = async (): Promise<void> => {
    try {
      const list = await readCameras(host.signal);
      cameras = list.cameras;
      updatesOn = list.updates;
    } catch (error) {
      if (!host.signal.aborted) say(explain(error), true);
    }
  };

  const act = async (work: () => Promise<unknown>, done: string): Promise<void> => {
    try {
      await work();
      say(done);
      await load();
    } catch (error) {
      say(explain(error), true);
    }
  };

  onMount(() => {
    void load();
    const timer = setInterval(() => void load(), 5000);
    host.signal.addEventListener('abort', () => clearInterval(timer), { once: true });
    return () => clearInterval(timer);
  });

  const edit = (c: Camera): void => {
    editing = c.id;
    copied = '';
    draft = { ...c.settings };
    changePassword = false;
  };

  // The other cameras whose settings can be taken over: those this person
  // paired, the server shows no one else's settings. Only the form is filled
  // in; nothing is sent before Save.
  const sources = (c: Camera): Camera[] => copySources(c.id, cameras ?? []);
  const takeOver = (id: string): void => {
    const from = cameras?.find((o) => o.id === id);
    if (!from) return;
    draft = copyFrom(from.settings, draft);
    copied = from.name;
  };

  const save = (c: Camera): Promise<void> => {
    // Drop the cleared keys: no key means "from the card".
    const body = Object.fromEntries(
      Object.entries(draft).filter(([k, v]) => v !== undefined && (changePassword || k !== 'still_password')),
    ) as Settings & { still_password?: string };
    return act(async () => {
      await saveSettings(c.id, body);
      editing = '';
    }, t('settings.saved', { name: c.name }));
  };

  const when = (iso?: string): string => (iso ? new Date(iso).toLocaleString() : '');
  const uptime = (s: number): string => {
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    return h ? `${h} h ${m} min` : `${m} min`;
  };
  const size = $derived(`${draft.width ?? ''}x${draft.height ?? ''}`);
  const num = (e: Event): number | undefined => {
    const v = (e.currentTarget as HTMLInputElement).value.trim();
    return v === '' ? undefined : Number(v);
  };
  const select =
    'h-control-height rounded-md border border-input bg-background px-3 text-body focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-ring';
</script>

  <div class="flex max-w-3xl flex-col {compact ? 'gap-3' : 'gap-section-gap p-panel-padding-mobile @lg/pane:p-panel-padding'}">
    {#if cameras === undefined}
      <p class="text-body text-muted-foreground">{t('cameras.loading')}</p>
    {:else if showWizard}
      <Wizard {cameras} onclose={() => (wizardOpen = false)} onpaired={() => void load()} />
    {:else}
      <div>
        <Button onclick={() => (wizardOpen = true)}>{t('wizard.open')}</Button>
      </div>
    {/if}

    {#each cameras ?? [] as c (c.id)}
      <section class="flex flex-col gap-3 rounded-md border border-border p-4">
        <header class="flex flex-wrap items-center gap-2">
          <h3 class="text-body font-semibold">{c.name}</h3>
          {#if !compact}
            <span class="text-caption text-muted-foreground">{c.id}</span>
          {/if}
          {#if c.live?.online}
            <Badge variant="success">{t('status.online')}</Badge>
          {:else if c.pairing.state === 'pending'}
            <Badge variant="secondary">{t('status.asking', { at: when(c.last_seen) })}</Badge>
          {:else}
            <Badge variant="secondary">{t('status.offline', { at: when(c.last_seen) })}</Badge>
          {/if}
          {#if compact && c.pairing.state === 'paired'}
            {#if c.live}
              <span class="text-caption text-muted-foreground">
                {[c.live.firmware, c.live.ip, `${c.live.fps.toFixed(1)} fps`, c.live.rssi_dbm < 0 ? `${c.live.rssi_dbm} dBm` : '']
                  .filter(Boolean)
                  .join(' · ')}
              </span>
            {/if}
            <span class="ml-auto flex gap-2">
              {#if c.may_change}
                <Button
                  size="sm"
                  variant="secondary"
                  aria-label={t('settings.of', { name: c.name })}
                  onclick={() => (editing === c.id ? (editing = '') : edit(c))}
                >
                  {t('settings.button')}
                </Button>
              {/if}
              <Button
                size="sm"
                variant="ghost"
                aria-expanded={!!open[c.id]}
                aria-label={t(open[c.id] ? 'list.closeOf' : 'list.openOf', { name: c.name })}
                onclick={() => (open[c.id] = !open[c.id])}
              >
                {t(open[c.id] ? 'list.close' : 'list.open')}
              </Button>
            </span>
          {/if}
        </header>

        {#if c.pairing.state !== 'paired'}
          {#if c.pairing.state === 'pending'}
            <p class="text-body">{t('pair.howto')}</p>
            {#if c.address}
              <p class="text-body">
                <a class="underline" href={`http://${c.address}/still`} target="_blank" rel="noopener noreferrer">
                  {t('wizard.s4.open', { address: c.address })}
                </a>
              </p>
            {/if}
            <div class="flex max-w-xs gap-2">
              <div class="min-w-0 flex-1">
                <Input
                  aria-label={t('pair.code')}
                  inputmode="numeric"
                  autocomplete="off"
                  maxlength={6}
                  value={codes[c.id] ?? ''}
                  oninput={(e) => (codes[c.id] = (e.currentTarget as HTMLInputElement).value)}
                />
              </div>
              <Button onclick={() => act(() => pairCamera(c.id, (codes[c.id] ?? '').replace(/\s/g, '')), t('pair.done', { name: c.name }))}>
                {t('pair.button')}
              </Button>
            </div>
          {:else}
            <p class="text-body text-muted-foreground">{t('pair.none')}</p>
          {/if}
          <div>
            <Button variant="ghost" onclick={() => act(() => forgetCamera(c.id), t('forget.done', { name: c.name }))}>
              {t('forget.button')}
            </Button>
          </div>
        {:else if !compact || open[c.id] || editing === c.id}
          <!-- In the compact list Settings opens the form alone. -->
          {@const full = !compact || open[c.id]}
          {#if c.live}
            {#if full}
              <dl class="grid grid-cols-2 gap-x-4 gap-y-1 text-body @md/pane:grid-cols-4">
                <dt class="text-muted-foreground">{t('status.firmware')}</dt><dd>{c.live.firmware}</dd>
                <dt class="text-muted-foreground">{t('status.uptime')}</dt><dd>{uptime(c.live.uptime_s)}</dd>
                <dt class="text-muted-foreground">{t('status.fps')}</dt><dd>{c.live.fps.toFixed(1)}</dd>
                <dt class="text-muted-foreground">{t('status.memory')}</dt><dd>{(c.live.mem_available_kb / 1024).toFixed(1)} MB</dd>
                <dt class="text-muted-foreground">{t('status.wifi')}</dt><dd>{c.live.rssi_dbm < 0 ? `${c.live.rssi_dbm} dBm` : c.live.rssi_dbm}</dd>
                {#if c.live.ip}<dt class="text-muted-foreground">{t('status.address')}</dt><dd>{c.live.ip}</dd>{/if}
                <dt class="text-muted-foreground">{t('status.pictures')}</dt><dd>{c.live.pictures}</dd>
                <dt class="text-muted-foreground">{t('status.size')}</dt><dd>{c.live.width} × {c.live.height}</dd>
              </dl>
            {/if}
            {#if c.live.settings_rev !== c.settings_rev}
              <p class="text-caption text-muted-foreground">{t('settings.onTheWay')}</p>
            {/if}
            {#if c.live.settings_error}
              <p class="text-caption text-destructive" role="alert">{t('settings.refused', { keys: c.live.settings_error })}</p>
            {/if}
          {/if}

          {#if full}
            {#if c.may_change || c.pairing.state !== 'paired'}
              <div class="flex max-w-md gap-2">
                <div class="min-w-0 flex-1">
                  <Input
                    aria-label={t('rename.label')}
                    maxlength={40}
                    value={names[c.id] ?? c.name}
                    oninput={(e) => (names[c.id] = (e.currentTarget as HTMLInputElement).value)}
                  />
                </div>
                <Button variant="secondary" onclick={() => act(() => renameCamera(c.id, names[c.id] ?? c.name), t('rename.done'))}>
                  {t('rename.button')}
                </Button>
              </div>
            {/if}

            <div class="flex flex-wrap gap-2">
              {#if c.may_change}
                <Button variant="secondary" disabled={!c.live?.online || c.log_asked} onclick={() => act(() => askLog(c.id), t('log.asked'))}>
                  {c.log_asked ? t('log.waiting') : t('log.button')}
                </Button>
                {#if !compact}
                  <Button variant="secondary" onclick={() => (editing === c.id ? (editing = '') : edit(c))}>
                    {t('settings.button')}
                  </Button>
                {/if}
                <Button variant="secondary" disabled={!c.live?.online} onclick={() => act(() => restart(c.id, 'camd'), t('restart.done'))}>
                  {t('restart.camd')}
                </Button>
                {#if confirm === c.id}
                  <Button variant="destructive" onclick={() => { confirm = ''; void act(() => restart(c.id, 'camera'), t('restart.done')); }}>
                    {t('restart.confirm')}
                  </Button>
                {:else}
                  <Button variant="secondary" disabled={!c.live?.online} onclick={() => (confirm = c.id)}>
                    {t('restart.camera')}
                  </Button>
                {/if}
                <Button variant="ghost" onclick={() => act(() => unpairCamera(c.id), t('unpair.done', { name: c.name }))}>
                  {t('unpair.button')}
                </Button>
              {:else}
                <p class="text-caption text-muted-foreground">{t('settings.notYours')}</p>
              {/if}
            </div>
          {/if}

          {#if editing === c.id}
            <div class="flex flex-col gap-3 rounded-md bg-muted p-3">
              <p class="text-caption text-muted-foreground">{t('settings.hint')}</p>
              {#if sources(c).length > 0}
                <label class="flex items-center justify-between gap-3 text-body">
                  {t('copy.label')}
                  <select
                    class={select}
                    value=""
                    onchange={(e) => {
                      const el = e.currentTarget as HTMLSelectElement;
                      takeOver(el.value);
                      el.value = '';
                    }}
                  >
                    <option value="">{t('copy.choose')}</option>
                    {#each sources(c) as o (o.id)}
                      <option value={o.id} disabled={!hasCopyable(o.settings)}>
                        {hasCopyable(o.settings) ? o.name : t('copy.nothing', { name: o.name })}
                      </option>
                    {/each}
                  </select>
                </label>
                <p class="text-caption text-muted-foreground" role="status">
                  {copied ? t('copy.done', { from: copied, to: c.name }) : t('copy.hint')}
                </p>
              {/if}
              <label class="flex items-center justify-between gap-3 text-body">
                {t('size.label')}
                <select
                  class={select}
                  value={size}
                  onchange={(e) => {
                    const [w, h] = (e.currentTarget as HTMLSelectElement).value.split('x').map(Number);
                    draft.width = w || undefined;
                    draft.height = h || undefined;
                  }}
                >
                  <option value="x">{t('settings.fromCard')}</option>
                  {#each sizes as [w, h] (`${w}x${h}`)}
                    <option value={`${w}x${h}`}>{w} × {h}</option>
                  {/each}
                </select>
              </label>
              <label class="flex items-center justify-between gap-3 text-body">
                {t('flip.label')}
                <select
                  class={select}
                  value={draft.flip === undefined ? '' : String(draft.flip)}
                  onchange={(e) => {
                    const v = (e.currentTarget as HTMLSelectElement).value;
                    draft.flip = v === '' ? undefined : Number(v);
                  }}
                >
                  <option value="">{t('settings.fromCard')}</option>
                  {#each [0, 1, 2, 3] as v (v)}
                    <option value={String(v)}>{t(`flip.${v}`)}</option>
                  {/each}
                </select>
              </label>
              {#each [['still_quality', 'quality'], ['still_min_interval_ms', 'interval'], ['still_max_clients', 'clients']] as const as [key, name] (key)}
                <label class="flex items-center justify-between gap-3 text-body">
                  {t(`${name}.label`)}
                  <div class="w-44 shrink-0">
                    <Input
                      inputmode="numeric"
                      placeholder={t('settings.fromCard')}
                      value={draft[key] === undefined ? '' : String(draft[key])}
                      oninput={(e) => (draft[key] = num(e))}
                    />
                  </div>
                </label>
              {/each}
              <label class="flex items-center justify-between gap-3 text-body">
                {t('user.label')}
                <div class="w-44 shrink-0">
                  <Input
                    autocomplete="off"
                    placeholder={t('settings.fromCard')}
                    value={draft.still_user ?? ''}
                    oninput={(e) => {
                      const v = (e.currentTarget as HTMLInputElement).value;
                      draft.still_user = v === '' ? undefined : v;
                    }}
                  />
                </div>
              </label>
              <label class="flex items-center gap-2 text-body">
                <Checkbox bind:checked={changePassword} />
                {t('settings.changePassword')}
              </label>
              {#if changePassword}
                <div class="flex gap-2">
                  <PasswordInput
                    label={t('password.label')}
                    autocomplete="new-password"
                    value={draft.still_password ?? ''}
                    oninput={(e) => (draft.still_password = (e.currentTarget as HTMLInputElement).value)}
                  />
                  <Button variant="secondary" onclick={() => (draft.still_password = newPassword())}>{t('password.new')}</Button>
                </div>
                <p class="text-caption text-muted-foreground">{t('settings.passwordNote')}</p>
              {/if}
              {#each [['ircut', 'ircut'], ['led', 'led'], ['rtsp', 'rtsp']] as const as [key, name] (key)}
                <label class="flex items-center justify-between gap-3 text-body">
                  {t(`${name}.label`)}
                  <select
                    class={select}
                    value={draft[key] === undefined ? '' : String(draft[key])}
                    onchange={(e) => {
                      const v = (e.currentTarget as HTMLSelectElement).value;
                      draft[key] = v === '' ? undefined : Number(v);
                    }}
                  >
                    <option value="">{t('settings.fromCard')}</option>
                    <option value="1">{t('settings.on')}</option>
                    <option value="0">{t('settings.off')}</option>
                  </select>
                </label>
              {/each}
              {#each [['rtsp_fps', 'rtspFps'], ['rtsp_kbps', 'rtspKbps']] as const as [key, name] (key)}
                <label class="flex items-center justify-between gap-3 text-body">
                  {t(`${name}.label`)}
                  <div class="w-44 shrink-0">
                    <Input
                      inputmode="numeric"
                      placeholder={t('settings.fromCard')}
                      value={draft[key] === undefined ? '' : String(draft[key])}
                      oninput={(e) => (draft[key] = num(e))}
                    />
                  </div>
                </label>
              {/each}
              <p class="text-caption text-muted-foreground">
                {t('rtsp.help', { address: `rtsp://${c.live?.ip || t('rtsp.camera')}/video` })}
              </p>
              <div class="flex gap-2">
                <Button onclick={() => save(c)}>{t('settings.save')}</Button>
                <Button variant="ghost" onclick={() => (editing = '')}>{t('settings.cancel')}</Button>
              </div>
            </div>
          {/if}

          {#if c.password_set_at}
            <p class="text-caption text-muted-foreground">{t('settings.passwordSetAt', { at: when(c.password_set_at) })}</p>
          {:else if c.password_pending}
            <p class="text-caption text-muted-foreground">{t('settings.passwordPending')}</p>
          {/if}

          {#if full}
            <Update camera={c} enabled={updatesOn} onchange={() => void load()} />

            {#if c.log}
              <p class="text-caption text-muted-foreground">{t('log.from', { at: when(c.log.at) })}</p>
              <CodeBlock label="camd.log" value={c.log.camd} download={`${c.id}-camd.log`} heightClass="h-64" />
              <CodeBlock label="boot.log" value={c.log.boot} download={`${c.id}-boot.log`} heightClass="h-40" />
            {/if}
          {/if}
        {/if}
      </section>
    {/each}
  </div>
