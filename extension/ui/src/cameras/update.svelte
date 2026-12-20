<!--
  One camera's update: what is offered, what came of the last one, and for
  the person who paired it, uploading a signed package (.bclup).
-->
<script lang="ts">
  import { Button } from '@prusa/connect-ui/primitives';

  import { type Camera, Refused, uploadUpdate, withdrawUpdate } from '../api';
  import { heldHost } from '../host';

  interface Props {
    camera: Camera;
    enabled: boolean;
    onchange: () => void;
  }

  const { camera, enabled, onchange }: Props = $props();
  const host = heldHost();
  const t = host.t;

  let file = $state<File | undefined>(undefined);
  let busy = $state(false);
  let message = $state('');
  let failed = $state(false);

  const offer = $derived(camera.update?.offer);
  const result = $derived(camera.update?.result);
  const running = $derived(camera.live?.firmware ?? camera.firmware);
  const when = (iso: string): string => new Date(iso).toLocaleString();

  const explain = (error: unknown): string => {
    if (error instanceof Refused) {
      const known = `error.${error.code}`;
      const text = t(known);
      return text !== known ? `${text} ${error.message}` : error.message;
    }
    return (error as Error).message;
  };

  const upload = async (): Promise<void> => {
    if (!file) return;
    busy = true;
    message = '';
    try {
      const { offer: o } = await uploadUpdate(camera.id, file);
      message = t('update.offered', { version: o.version });
      failed = false;
      file = undefined;
      onchange();
    } catch (error) {
      message = explain(error);
      failed = true;
    } finally {
      busy = false;
    }
  };

  const withdraw = async (): Promise<void> => {
    busy = true;
    try {
      await withdrawUpdate(camera.id);
      message = t('update.withdrawn');
      failed = false;
      onchange();
    } catch (error) {
      message = explain(error);
      failed = true;
    } finally {
      busy = false;
    }
  };
</script>

<div class="flex flex-col gap-2 border-t border-border pt-3">
  <h4 class="text-body font-semibold">{t('update.title')}</h4>
  <p class="text-caption text-muted-foreground">{t('update.running', { version: running })}</p>

  {#if offer}
    <p class="text-body">
      {t('update.waiting', { version: offer.version, files: offer.files.join(', '), at: when(offer.at) })}
    </p>
    {#if offer.files.includes('lp_app.sh')}
      <p class="text-caption text-destructive" role="note">{t('update.scriptWarning')}</p>
    {/if}
  {/if}

  {#if result}
    <p class={result.ok ? 'text-body' : 'text-body text-destructive'}>
      {result.ok
        ? t('update.done', { version: result.version, at: when(result.at) })
        : t('update.failed', { version: result.version, reason: result.reason ?? '', at: when(result.at) })}
    </p>
  {/if}

  {#if camera.may_change}
    {#if !enabled}
      <p class="text-caption text-muted-foreground">{t('update.off')}</p>
    {:else}
      <div class="flex flex-wrap items-center gap-2">
        <input
          type="file"
          accept=".bclup"
          aria-label={t('update.file')}
          class="text-body"
          onchange={(e) => (file = (e.currentTarget as HTMLInputElement).files?.[0])}
        />
        <Button disabled={!file || busy} onclick={upload}>{t('update.upload')}</Button>
        {#if offer}
          <Button variant="ghost" disabled={busy} onclick={withdraw}>{t('update.withdraw')}</Button>
        {/if}
      </div>
      <p class="text-caption text-muted-foreground">{t('update.howto')}</p>
    {/if}
  {/if}

  {#if message}
    <p class={failed ? 'text-caption text-destructive' : 'text-caption text-muted-foreground'} role="status">
      {message}
    </p>
  {/if}
</div>
