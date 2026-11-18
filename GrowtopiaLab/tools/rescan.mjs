import { readFile, writeFile } from 'node:fs/promises';
import { spawnSync } from 'node:child_process';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const [profileFile, beforeFile, afterFile, outputFile] = process.argv.slice(2);
if (!outputFile) {
  console.error('node tools/rescan.mjs <profile.json> <baseline-snapshot.exe> <new-snapshot.exe> <new-report.json>');
  process.exit(2);
}
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const scanner = path.join(root, 'build', 'Release', 'lab-scan.exe');
const profile = JSON.parse(await readFile(profileFile, 'utf8'));
if (profile.schema !== 1 || !Array.isArray(profile.features)) throw new Error('Unsupported profile schema.');
const run = args => {
  const result = spawnSync(scanner, args, { encoding: 'utf8', windowsHide: true, timeout: 60000,
    maxBuffer: 16 * 1024 * 1024 });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(result.stderr.trim() || `Scanner exited ${result.status}`);
  return JSON.parse(result.stdout);
};
const before = run(['inspect', path.resolve(beforeFile)]);
const after = run(['inspect', path.resolve(afterFile)]);
if (profile.snapshot_sha256 !== before.identity.sha256) {
  throw new Error('Baseline snapshot does not match the profile SHA-256. No candidates were generated.');
}
const features = [];
for (const feature of profile.features) {
  if (typeof feature.id !== 'string' || typeof feature.pattern !== 'string' || !feature.pattern.trim()) {
    features.push({ id: feature.id ?? 'unknown', status: 'unresolved', reason: 'No evidenced signature in the baseline profile.' });
    continue;
  }
  const result = run(['compare', path.resolve(beforeFile), path.resolve(afterFile), feature.pattern, feature.section ?? '.text']);
  let relative_target = null;
  if (feature.rel32 && result.after_matches.length === 1) {
    relative_target = run(['resolve', path.resolve(afterFile), feature.pattern,
      String(feature.rel32.instruction_offset), String(feature.rel32.displacement_offset),
      String(feature.rel32.instruction_length), feature.section ?? '.text']);
  }
  features.push({ id: feature.id, pattern: feature.pattern, section: feature.section ?? '.text',
    status: result.status, before_matches: result.before_matches, after_matches: result.after_matches,
    relative_target,
    semantic_validation_required: true, runtime_validation_required: true,
    verified_for_name_writes: false });
}
const report = { schema: 1, source_profile: path.resolve(profileFile),
  before: { path: path.resolve(beforeFile), ...before.identity },
  after: { path: path.resolve(afterFile), ...after.identity },
  features, verified_for_name_writes: false,
  notes: ['Unique byte matches are candidates, not function or field identity.',
    'Pointer chains must be revalidated in the current process after each start/world change.',
    'Packed on-disk files and loaded-code snapshots are different representations; compare like with like.'] };
await writeFile(outputFile, JSON.stringify(report, null, 2), { flag: 'wx' });
console.log(`Saved ${features.length} feature results to ${path.resolve(outputFile)}`);
for (const feature of features) console.log(`${feature.id}: ${feature.status}`);
