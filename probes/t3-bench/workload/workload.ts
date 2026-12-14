// A fixed, engine-neutral workload built from t3code-360's own client state
// code: its shell and thread reducers and its view model. See README.md for
// the contract. Everything is synthetic and deterministic; evaluation
// generates the data, and each call parses its pre-serialized frame as the
// client parses WebSocket messages.
import { applyShellItem, emptyShell, type ShellState } from "UPSTREAM/t3/shell-state";
import { applyThreadItem, emptyThreadDetail, type ThreadDetail } from "UPSTREAM/t3/thread-state";
import { messagesFromDetail, projectFromShell, threadFromShell } from "UPSTREAM/threads/view-model";

const SEED = 0x7e3c0de;
const PROJECTS = 24;
const THREADS = 1200;
const SWITCHES = 64;
const UPDATES = 2000;
const CHAT_WINDOW = 30; // the chat renders the latest 30 messages
const BASE_MS = Date.parse("2026-12-01T12:00:00.000Z");

// ---- Deterministic synthetic data -----------------------------------------

let state = SEED;
function random() {
  state = (state + 0x6d2b79f5) | 0;
  let t = Math.imul(state ^ (state >>> 15), 1 | state);
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
}
const pick = <T,>(list: T[]) => list[Math.floor(random() * list.length)];
const between = (low: number, high: number) => low + Math.floor(random() * (high - low + 1));
const iso = (ms: number) => new Date(ms).toISOString();

const WORDS = ("the a to of and in that is for it with as on this be by from at or an are config build " +
  "thread state render frame shell reducer console xbox swap chain texture atlas glyph layout yoga " +
  "quickjs hermes bun engine bundle parse snapshot stream token update view model sidebar focus " +
  "controller vblank fence queue commit test fixture deploy package manifest import export module").split(" ");
function words(count: number) {
  const out: string[] = [];
  for (let index = 0; index < count; index++) out.push(pick(WORDS));
  return out.join(" ");
}
function paragraphs(count: number) {
  const out: string[] = [];
  for (let index = 0; index < count; index++) out.push(`${words(between(12, 60))}.`);
  return out.join("\n\n");
}

const MODELS = [
  ["claudeAgent", "claude-opus-4-5"], ["claudeAgent", "claude-sonnet-4-5"], ["codex", "gpt-5-codex"],
  ["codex", "gpt-5-1"], ["gemini", "gemini-3-pro"], ["opencode", "kimi-k2"],
];
const RUN_STATUSES = ["completed", "completed", "completed", "completed", "running", "waiting", "failed", "interrupted", "idle"];

const projects = [];
for (let index = 0; index < PROJECTS; index++) {
  projects.push({ id: `project-${index}`, title: index === 0 ? "No project" : `${pick(WORDS)}-${pick(WORDS)} ${index}`,
                  workspaceRoot: `/work/project-${index}`, archivedAt: null, updatedAt: iso(BASE_MS - index * 977_000) });
}

const shellThreads: any[] = [];
for (let index = 0; index < THREADS; index++) {
  const [provider, model] = pick(MODELS);
  const status = pick(RUN_STATUSES);
  const updatedMs = BASE_MS - index * 61_337 - between(0, 60_000);
  const id = `thread-${index}`;
  const isSubagent = random() < 0.15;
  const settled = status === "completed" && random() < 0.5;
  shellThreads.push({
    id, projectId: `project-${index % PROJECTS}`, title: words(between(2, 9)),
    providerInstanceId: provider, modelSelection: { instanceId: provider, model, options: [{ id: "effort", value: "high" }] },
    runtimeMode: "full-access", branch: random() < 0.2 ? null : `amp/${pick(WORDS)}-${index}`,
    lineage: { parentThreadId: isSubagent ? `thread-${index - 1}` : null, rootThreadId: isSubagent ? "thread-0" : id },
    status, activeRunId: status === "running" || status === "waiting" ? `run-${index}-live` : null,
    pendingRuntimeRequest: status === "waiting" ? { id: `request-${index}`, kind: "command", blocking: true } : null,
    latestUserMessageAt: iso(updatedMs - 5_000), createdAt: iso(updatedMs - 3_600_000), updatedAt: iso(updatedMs),
    archivedAt: random() < 0.05 ? iso(updatedMs) : null, deletedAt: null,
    settledAt: settled ? iso(updatedMs) : null, settledOverride: random() < 0.03 ? "active" : null,
  });
}
const shellFrame = JSON.stringify({ _tag: "Chunk", requestId: "1", values: [
  { kind: "snapshot", snapshot: { snapshotSequence: 1000, projects, threads: shellThreads, olderSettled: { counts: [{ projectId: "project-1", count: 57 }] } } },
  { kind: "synchronized" },
] });

function turnItem(threadId: string, runId: string, ordinal: number, ms: number, fields: object) {
  return { id: `${threadId}-item-${ordinal}`, threadId, runId, nodeId: null, parentItemId: null, ordinal, status: "completed",
           title: null, startedAt: iso(ms - 4_000), completedAt: iso(ms), updatedAt: iso(ms), ...fields };
}
function itemFields(): object {
  const roll = random();
  if (roll < 0.25) return { type: "reasoning", text: paragraphs(between(1, 3)), streaming: false };
  if (roll < 0.5) return { type: "command_execution", input: `${pick(WORDS)} --${pick(WORDS)} ${words(between(1, 6))}` };
  if (roll < 0.62) return { type: "file_change", fileName: `src/${pick(WORDS)}/${pick(WORDS)}.ts`, additions: between(0, 80), deletions: between(0, 40) };
  if (roll < 0.7) return { type: "file_search", pattern: `**/${pick(WORDS)}*` };
  if (roll < 0.76) return { type: "web_search", patterns: [words(3), words(2)] };
  if (roll < 0.82) return { type: "subagent", providerInstanceId: pick(MODELS)[0], prompt: words(between(5, 20)) };
  if (roll < 0.86) return { type: "dynamic_tool", toolName: pick(WORDS) };
  if (roll < 0.9) return { type: "checkpoint" };
  return { type: "todo_list" };
}

// One run: a user message, some work, and an assistant reply.
function runItems(threadId: string, runIndex: number, ordinal: number, ms: number) {
  const runId = `${threadId}-run-${runIndex}`;
  const list = [turnItem(threadId, runId, ordinal++, ms, { type: "user_message", text: paragraphs(between(1, 2)) })];
  for (let step = between(0, 12); step > 0; step--) list.push(turnItem(threadId, runId, ordinal++, ms + step * 1000, itemFields()));
  if (random() < 0.08) list.push(turnItem(threadId, runId, ordinal++, ms, { type: "approval_request", requestId: `${runId}-approval`, requestKind: "command", prompt: words(8) }));
  list.push(turnItem(threadId, runId, ordinal++, ms + 20_000, { type: "assistant_message", text: paragraphs(between(1, 6)), streaming: false }));
  return { runId, list };
}

// The threads opened, in switch order, and a snapshot frame for each.
const switchFrames: string[] = [];
const switchIds: string[] = [];
for (let index = 0; index < SWITCHES; index++) {
  let threadIndex = (index * 37 + 5) % THREADS;
  while (shellThreads[threadIndex].lineage.parentThreadId !== null || shellThreads[threadIndex].archivedAt !== null) threadIndex = (threadIndex + 1) % THREADS;
  const threadId = shellThreads[threadIndex].id;
  const items: any[] = [];
  const runs: any[] = [];
  let ordinal = 1;
  for (let runIndex = 0, count = between(2, 24); runIndex < count; runIndex++) {
    const ms = BASE_MS - (count - runIndex) * 300_000;
    const { runId, list } = runItems(threadId, runIndex, ordinal, ms);
    ordinal += list.length;
    items.push(...list);
    runs.push({ id: runId, status: "completed", startedAt: iso(ms), completedAt: iso(ms + 25_000) });
  }
  switchIds.push(threadId);
  switchFrames.push(JSON.stringify({ _tag: "Chunk", requestId: String(index + 2), values: [
    { kind: "snapshot", snapshotSequence: 2000 + index, hasMoreHistory: runs.length > 20,
      projection: { runs, runtimeRequests: [], visibleTurnItems: items.map((item, position) => ({ position, visibility: "local", item })) } },
    { kind: "synchronized" },
  ] }));
}

// The stream into the last opened thread: runs of a user message, work items
// that start and finish, and an assistant reply growing one chunk of 1-4
// words per update; plus other threads' sidebar changes every 10th update.
const streamThread = switchIds[SWITCHES - 1];
const streamShell = shellThreads.find((thread) => thread.id === streamThread);
const updateFrames: string[] = [];
const updateTimes: number[] = [];
{
  let sequence = 5000;
  let ordinal = 100_000;
  let runIndex = 1000;
  let ms = BASE_MS;
  let pending: object[] = [];
  const frame = (values: object[]) => updateFrames.push(JSON.stringify({ _tag: "Chunk", requestId: String(SWITCHES + 1), values }));
  const event = (type: string, payload: object) => ({ kind: "event", sequence: ++sequence, event: { type, threadId: streamThread, payload } });
  const shellUpdate = (thread: object) => ({ kind: "thread.updated", sequence: ++sequence, location: "active", thread });
  while (updateFrames.length < UPDATES) {
    const runId = `${streamThread}-run-${runIndex++}`;
    const started = { id: runId, status: "running", startedAt: iso(ms), completedAt: null };
    const user = turnItem(streamThread, runId, ordinal++, ms, { type: "user_message", text: paragraphs(1) });
    pending.push(event("run.created", started), event("turn-item.updated", user),
      shellUpdate({ ...streamShell, status: "running", activeRunId: runId, updatedAt: iso(ms), latestUserMessageAt: iso(ms) }));
    const steps = between(1, 5);
    const target = paragraphs(between(2, 5)).split(" ");
    const reply = turnItem(streamThread, runId, ordinal + steps, ms, { type: "assistant_message", text: "", streaming: true, status: "running", completedAt: null });
    for (let step = 0; step < steps; step++) {
      const work = turnItem(streamThread, runId, ordinal + step, ms, itemFields());
      pending.push(event("turn-item.updated", { ...work, status: "running", completedAt: null }));
      frame(pending);
      updateTimes.push(ms += 400);
      pending = [event("turn-item.updated", { ...work, updatedAt: iso(ms) })];
    }
    ordinal += steps + 1;
    for (let shown = 0; shown < target.length && updateFrames.length < UPDATES; ) {
      shown = Math.min(target.length, shown + between(1, 4));
      const done = shown === target.length;
      ms += 50;
      pending.push(event("turn-item.updated", { ...reply, text: target.slice(0, shown).join(" "), streaming: !done,
        status: done ? "completed" : "running", completedAt: done ? iso(ms) : null, updatedAt: iso(ms) }));
      if (done) pending.push(event("run.updated", { ...started, status: "completed", completedAt: iso(ms) }),
        shellUpdate({ ...streamShell, status: "completed", activeRunId: null, updatedAt: iso(ms) }));
      if (updateFrames.length % 10 === 9) {
        const other = shellThreads[between(0, THREADS - 1)];
        pending.push(shellUpdate({ ...other, status: pick(RUN_STATUSES), updatedAt: iso(ms) }));
      }
      frame(pending);
      updateTimes.push(ms);
      pending = [];
    }
  }
}

// ---- The client's work, timed by the harness --------------------------------

let shell: ShellState = emptyShell;
let detail: ThreadDetail = emptyThreadDetail("");
let sidebarSum = 0;

// Checksums read a few fields of each output, cheaply, so they stay small next
// to the work measured.
function mix(hash: number, value: number) {
  return Math.imul(hash ^ (value | 0), 16777619) >>> 0;
}
function mixText(hash: number, text: string) {
  hash = mix(hash, text.length);
  return text.length ? mix(mix(hash, text.charCodeAt(0)), text.charCodeAt(text.length - 1)) : hash;
}

// The store's sidebar: listed threads, newest first, minus settled idle ones.
function sidebar(nowMs: number) {
  const listed = [...shell.threads.values()]
    .filter((thread) => thread.lineage.parentThreadId === null && thread.archivedAt === null && thread.deletedAt === null)
    .sort((left, right) => right.updatedAt.localeCompare(left.updatedAt));
  const threads = listed.map((thread) => threadFromShell(thread, nowMs)).filter((thread) => !thread.isSettled || thread.status !== "idle");
  let hash = mix(2166136261, threads.length);
  for (const thread of threads) hash = mix(mixText(mixText(hash, thread.id), thread.model), thread.minutesAgo * 8 + thread.status.length);
  return hash;
}

const KINDS: Record<string, number> = { user: 1, assistant: 2, work: 3, subagents: 4, approval: 5, question: 6, error: 7 };
function chat(nowMs: number) {
  const messages = messagesFromDetail(detail, nowMs).slice(-CHAT_WINDOW);
  let hash = mix(2166136261, messages.length);
  for (const message of messages) {
    hash = mixText(mix(hash, KINDS[message.kind]), message.id);
    if (message.kind === "user" || message.kind === "assistant") hash = mixText(hash, message.text);
    if (message.kind === "work") hash = mix(mix(hash, message.steps.length), message.seconds);
    if (message.kind === "assistant") hash = mix(hash, message.isStreaming ? 1 : 0);
  }
  return hash;
}

function parseValues(frame: string) {
  return JSON.parse(frame).values;
}

function benchInit() {
  shell = emptyShell;
  for (const item of parseValues(shellFrame)) shell = applyShellItem(shell, item);
  let hash = 2166136261;
  for (const project of shell.projects.values()) hash = mixText(hash, projectFromShell(project).badge);
  sidebarSum = sidebar(BASE_MS);
  return mix(hash, sidebarSum);
}

function benchSwitch(index: number) {
  detail = emptyThreadDetail(switchIds[index]);
  for (const item of parseValues(switchFrames[index])) detail = applyThreadItem(detail, item);
  return mix(chat(BASE_MS), detail.items.length);
}

function benchUpdate(index: number) {
  const nowMs = updateTimes[index];
  let shellChanged = false;
  for (const item of parseValues(updateFrames[index])) {
    if (item.kind === "event") detail = applyThreadItem(detail, item);
    else {
      shell = applyShellItem(shell, item);
      shellChanged = true;
    }
  }
  if (shellChanged) sidebarSum = sidebar(nowMs);
  return mix(chat(nowMs), sidebarSum);
}

const g = globalThis as any;
g.benchInit = benchInit;
g.benchSwitch = benchSwitch;
g.benchUpdate = benchUpdate;
g.benchInfo = { threads: THREADS, switches: SWITCHES, updates: UPDATES, seed: SEED, shellBytes: shellFrame.length, expected: EXPECTED };
