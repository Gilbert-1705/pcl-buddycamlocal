// Taking over the settings of another camera.
import type { Camera, Settings } from './api';

// What belongs to one camera and is left alone: how it is mounted (flip) and
// the picture user, which other programs have in their addresses. The picture
// password is not in Settings at all; the server does not keep it.
const own = ['flip', 'still_user'] as const;

type Loose = { [K in keyof Settings]: Settings[K] | undefined };

const without = <T extends Loose>(s: T): Loose => {
  const out: Loose = { ...s };
  for (const k of own) delete out[k];
  return out;
};

/**
 * The cameras whose settings can be taken over into the form of camera `id`:
 * paired by the same person. Of anyone else's the server sends empty settings,
 * which would read as "nothing set here".
 */
export const copySources = <T extends Pick<Camera, 'id' | 'may_change'>>(id: string, cameras: readonly T[]): T[] =>
  cameras.filter((o) => o.id !== id && o.may_change);

/** Something was set on the page that can be taken over. */
export const hasCopyable = (s: Settings): boolean => Object.values(without(s)).some((v) => v !== undefined);

/**
 * The form `to` with the settings of `from`. A value `from` keeps on its card
 * is not known here, so it goes back to "from the card" in the form as well.
 */
export const copyFrom = <T extends Loose>(from: Settings, to: T): T => {
  const rest = Object.fromEntries(
    Object.entries(to).filter(([k]) => (own as readonly string[]).includes(k) || k === 'still_password'),
  );
  return { ...without(from), ...rest } as T;
};
