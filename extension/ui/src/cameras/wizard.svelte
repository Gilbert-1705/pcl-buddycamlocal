<!--
  Adding a camera, step by step: settings file, network, start, picture,
  code. It reads the list the Cameras page polls and pairs through the same
  API; nothing here talks to the camera itself.
-->
<script lang="ts">
  import { Button, Input } from '@prusa/connect-ui/primitives';

  import { type Camera, namespace, pairCamera, Refused } from '../api';
  import { heldHost } from '../host';

  interface Props {
    cameras: Camera[] | undefined;
    onclose: () => void;
    onpaired: () => void;
  }

  const { cameras, onclose, onpaired }: Props = $props();
  const host = heldHost();
  const t = host.t;

  // Cameras already asking when the assistant opened still count: the card
  // may have gone in before the button was pressed.
  let step = $state(1);
  let chosen = $state('');
  let code = $state('');
  let problem = $state('');
  let busy = $state(false);
  let pairedName = $state('');

  const asking = $derived((cameras ?? []).filter((c) => c.pairing.state === 'pending'));
  const camera = $derived(asking.find((c) => c.id === chosen) ?? asking[0]);
  // From the sidebar page as well as from the settings tab; what stands
  // before either is a prefix the app may be served under. The app names a tab
  // by the module and the tab's id.
  const setupHref = `${window.location.pathname.replace(/\/(m|settings)\/.*$/, '')}/settings/extensions/${namespace}/${namespace}.setup`;
  const server = window.location.host;
  const port = window.location.port || '443';

  // Step 3 moves on by itself once a camera asks.
  $effect(() => {
    if (step === 3 && asking.length > 0) step = 4;
  });

  const pair = async (): Promise<void> => {
    if (!camera) return;
    busy = true;
    problem = '';
    try {
      await pairCamera(camera.id, code.replace(/\s/g, ''));
      pairedName = camera.name;
      step = 6;
      onpaired();
    } catch (error) {
      if (error instanceof Refused) {
        const known = `error.${error.code}`;
        const text = t(known);
        problem = text !== known ? text : error.message;
      } else {
        problem = (error as Error).message;
      }
    } finally {
      busy = false;
    }
  };

  const steps = ['wizard.s1', 'wizard.s2', 'wizard.s3', 'wizard.s4', 'wizard.s5'];
</script>

<section class="flex flex-col gap-4 rounded-md border-2 border-primary p-4" aria-labelledby="wizard-title">
  <header class="flex items-center justify-between gap-2">
    <h3 id="wizard-title" class="text-body font-semibold">{t('wizard.title')}</h3>
    <Button variant="ghost" onclick={onclose}>{t('wizard.close')}</Button>
  </header>

  {#if step <= 5}
    <ol class="flex flex-wrap gap-x-4 gap-y-1 text-caption">
      {#each steps as key, i (key)}
        <li class={i + 1 === step ? 'font-semibold' : 'text-muted-foreground'}>{i + 1}. {t(key)}</li>
      {/each}
    </ol>
  {/if}

  {#if step === 1}
    <p class="text-body">{t('wizard.s1.text')}</p>
    <p class="text-body"><a class="underline" href={setupHref}>{t('wizard.s1.link')}</a></p>
    <p class="text-caption text-muted-foreground">{t('wizard.s1.note')}</p>
  {:else if step === 2}
    <p class="text-body">{t('wizard.s2.text', { server })}</p>
    <ul class="list-disc pl-5 text-body">
      <li>{t('wizard.s2.firewall', { host: window.location.hostname, port })}</li>
      <li>{t('wizard.s2.dns')}</li>
      <li>{t('wizard.s2.time')}</li>
    </ul>
  {:else if step === 3}
    <p class="text-body">{t('wizard.s3.text')}</p>
    <p class="text-body text-muted-foreground" role="status">{t('wizard.s3.waiting')}</p>
    <p class="text-caption text-muted-foreground">{t('wizard.s3.slow')}</p>
  {:else if step === 4 && camera}
    {#if asking.length > 1}
      <label class="flex items-center gap-2 text-body">
        {t('wizard.s4.which')}
        <select
          class="h-control-height rounded-md border border-input bg-background px-3 text-body"
          value={camera.id}
          onchange={(e) => (chosen = (e.currentTarget as HTMLSelectElement).value)}
        >
          {#each asking as c (c.id)}
            <option value={c.id}>{c.name}{c.address ? ` (${c.address})` : ''}</option>
          {/each}
        </select>
      </label>
    {/if}
    <p class="text-body">{t('wizard.s4.text', { name: camera.name })}</p>
    {#if camera.address}
      <p class="text-body">
        <a class="underline" href={`http://${camera.address}/still`} target="_blank" rel="noopener noreferrer">
          {t('wizard.s4.open', { address: camera.address })}
        </a>
      </p>
    {:else}
      <p class="text-body">{t('wizard.s4.noAddress')}</p>
    {/if}
    <p class="text-caption text-muted-foreground">{t('wizard.s4.login')}</p>
  {:else if step === 5 && camera}
    <p class="text-body">{t('wizard.s5.text')}</p>
    <div class="flex max-w-xs gap-2">
      <div class="min-w-0 flex-1">
        <Input
          aria-label={t('pair.code')}
          inputmode="numeric"
          autocomplete="off"
          maxlength={7}
          value={code}
          oninput={(e) => (code = (e.currentTarget as HTMLInputElement).value)}
        />
      </div>
      <Button disabled={busy || !/^\s*\d{3}\s?\d{3}\s*$/.test(code)} onclick={pair}>{t('pair.button')}</Button>
    </div>
    {#if problem}
      <p class="text-caption text-destructive" role="alert">{problem}</p>
    {/if}
  {:else if step === 4 || step === 5}
    <p class="text-body text-muted-foreground" role="status">{t('wizard.s3.waiting')}</p>
  {:else if step === 6}
    <p class="text-body">{t('wizard.done', { name: pairedName })}</p>
    <p class="text-caption text-muted-foreground">{t('wizard.done.next')}</p>
  {/if}

  <footer class="flex gap-2">
    {#if step > 1 && step <= 5}
      <Button variant="secondary" onclick={() => (step = step === 4 ? 2 : step - 1)}>{t('wizard.back')}</Button>
    {/if}
    {#if step === 1 || step === 2}
      <Button onclick={() => (step = asking.length > 0 && step === 2 ? 4 : step + 1)}>{t('wizard.next')}</Button>
    {:else if step === 4}
      <Button onclick={() => (step = 5)}>{t('wizard.s4.seen')}</Button>
    {:else if step === 6}
      <Button onclick={onclose}>{t('wizard.finish')}</Button>
    {/if}
  </footer>
</section>
