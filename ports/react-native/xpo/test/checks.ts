// Exercises the Xpo natives through upstream's own JS packages, bundled from
// the pinned react-native-xbox-360 checkout. `__test` is the test host's.
import { playToneAsync, getStatsAsync, isAvailableAsync as audioAvailable } from "xpo-audio";
import { getUserAsync, kernelVersion, dashboardVersion, processorCount, totalMemory, language, region, videoMode, getFreeMemoryAsync, getEthernetLinkStatusAsync } from "xpo-device";
import { impactAsync, selectionAsync, ImpactFeedbackStyle } from "xpo-haptics";
import { AsyncStorage, FileSystem } from "xpo-storage";

declare const __test: {
  report(name: string, ok: boolean, detail?: string): void;
  note(text: string): void;
  rawContains(path: string, needle: string): boolean;
  rumbleResult(): number;
  frames(): number;
  audioError(): string;
  done(): void;
};

const check = (name: string, ok: boolean, detail = "") => __test.report(name, ok, detail);

async function rejects(promise: Promise<unknown>, code: string) {
  try {
    await promise;
    return false;
  } catch (error) {
    return (error as { code?: string }).code === code;
  }
}

const sleep = (ms: number) => new Promise<void>((resolve) => setTimeout(resolve, ms));

async function run() {
  // As T3 does on a thread switch, before the output can have opened: the
  // tone is dropped and must settle at once rather than wait for audio.
  const toneStart = Date.now();
  await playToneAsync({ frequency: 660, durationMs: 35, volume: 0.12, waveform: "triangle" });
  check("A tone before audio is ready settles at once", Date.now() - toneStart < 1000, `${Date.now() - toneStart} ms`);

  // Persists across launches: each run sees the previous run's count.
  const previous = Number((await AsyncStorage.getItem("launches")) ?? "0");
  const secret = `session-${Date.now()}-${Math.random().toString(36).slice(2)}`;
  await AsyncStorage.setItem("launches", String(previous + 1));
  await AsyncStorage.setItem("session", JSON.stringify({ token: secret, expiresAtMs: Date.now() + 1e6 }));
  await AsyncStorage.setItem("serverAddress", "ws://192.168.88.2:3773");
  __test.note(`Launch ${previous + 1} (previous runs stored ${previous})`);
  check("AsyncStorage round-trip", (await AsyncStorage.getItem("serverAddress")) === "ws://192.168.88.2:3773" &&
    JSON.parse((await AsyncStorage.getItem("session"))!).token === secret);
  await AsyncStorage.removeItem("session");
  check("AsyncStorage removeItem", (await AsyncStorage.getItem("session")) === null &&
    (await AsyncStorage.getAllKeys()).sort().join() === "launches,serverAddress");
  await AsyncStorage.setItem("session", JSON.stringify({ token: secret }));

  // AsyncStorage writes through FileSystem; read the file back from disk.
  const file = "rnx-storage.json";
  const stored = JSON.parse(await FileSystem.readAsStringAsync(file));
  check("Storage file holds the entries", JSON.parse(stored.session).token === secret);
  const info = await FileSystem.getInfoAsync(file);
  check("getInfoAsync reports the plaintext size", info.exists && !info.isDirectory && info.size === JSON.stringify(stored).length,
    `size ${info.size}`);
  check("File on disk is encrypted (DPAPI)", !__test.rawContains(info.uri, secret) && !__test.rawContains(info.uri, "serverAddress"));

  const margins = `${FileSystem.sharedDirectory}screen.json`;
  await FileSystem.writeAsStringAsync(margins, JSON.stringify({ horizontal: 0.04, vertical: 0.03 }));
  check("Display margins persist (xpo-display's file)", JSON.parse(await FileSystem.readAsStringAsync(margins)).vertical === 0.03);

  check("Missing file reports exists=false", !(await FileSystem.getInfoAsync("missing.json")).exists);
  check("Reading a missing file rejects", await rejects(FileSystem.readAsStringAsync("missing.json"), "ERR_FILE_NOT_FOUND"));
  check("Paths outside storage are refused",
    (await rejects(FileSystem.readAsStringAsync("..\\..\\AppxManifest.xml"), "ERR_FILE_OUTSIDE_ROOT")) &&
    (await rejects(FileSystem.writeAsStringAsync("C:\\escape.txt", "x"), "ERR_FILE_OUTSIDE_ROOT")) &&
    (await rejects(FileSystem.writeAsStringAsync("a.txt:stream", "x"), "ERR_FILE_OUTSIDE_ROOT")));
  await FileSystem.writeAsStringAsync("plain.txt", "unprotected");
  await FileSystem.deleteAsync("plain.txt");
  check("deleteAsync removes the file", !(await FileSystem.getInfoAsync("plain.txt")).exists);

  __test.note(`Device: OS ${kernelVersion}, ${dashboardVersion}, ${processorCount} cores, ${Math.round(totalMemory / 1048576)} MB, ` +
    `${language}-${region}, ${videoMode.width}x${videoMode.height} ${videoMode.refreshRate} Hz`);
  check("Device constants", typeof kernelVersion === "string" && kernelVersion !== "unknown" && processorCount > 0 && totalMemory > 0);
  const user = await getUserAsync(0);
  __test.note(`User 0: ${user.signInState}, gamertag ${user.gamertag ?? "(none)"}`);
  check("getUserAsync answers", typeof user.signInState === "string");
  const free = await getFreeMemoryAsync();
  const link = await getEthernetLinkStatusAsync();
  __test.note(`App memory headroom ${Math.round(free / 1048576)} MB; ethernet ${link.isConnected ? `${link.speedInMbps} Mb/s` : "not connected"}`);
  check("Free memory", free > 0);

  const askStart = Date.now();
  const availableAtOnce = await audioAvailable();
  check("audioStart returns without waiting for the device", Date.now() - askStart < 50, `${Date.now() - askStart} ms`);
  const framesBefore = __test.frames();
  const waitStart = Date.now();
  let available = availableAtOnce;
  while (!available && Date.now() - waitStart < 10000) {
    await sleep(100);
    available = await audioAvailable();
  }
  const startMs = Date.now() - waitStart;
  // Watch at least 250 ms: audio may open within a few frames, and a stall
  // shows as no frames at all. Require a quarter of 60 fps.
  while (Date.now() - waitStart < 250) await sleep(50);
  const frames = __test.frames() - framesBefore;
  const watchedMs = Date.now() - waitStart;
  check("Frames keep drawing while audio starts", frames >= Math.max(3, (watchedMs / 1000) * 15), `${frames} frames in ${watchedMs} ms`);
  check("Audio device starts", available, available ? `${startMs} ms after asking` : `not within 10 s: ${__test.audioError()}`);
  const started = Date.now();
  await playToneAsync({ frequency: 660, durationMs: 35, volume: 0.12, waveform: "triangle" });
  await playToneAsync({ frequency: 990, durationMs: 120, volume: 0.15, waveform: "sine" });
  const elapsed = Date.now() - started;
  const stats = await getStatsAsync();
  check("Tones play to the end", elapsed >= 150 && elapsed < 2000 && stats.peakLevel > 0.05 && stats.submittedFrameCount > 0,
    `${elapsed} ms, peak ${stats.peakLevel.toFixed(3)}, ${stats.submittedFrameCount} frames`);

  await selectionAsync();
  await impactAsync(ImpactFeedbackStyle.Medium);
  const rumble = __test.rumbleResult();
  // 1 applied, 3 no gamepad attached: both are honest outcomes; 2 is a failure.
  check("Gamepad rumble", rumble === 1 || rumble === 3, ["none", "applied", "SDL refused", "no gamepad"][rumble]);
}

run().catch((error) => check(`Uncaught: ${error?.message ?? error}`, false)).finally(() => __test.done());
