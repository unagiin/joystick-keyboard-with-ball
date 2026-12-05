// Builds a logic test for WebAssembly with clang and runs it.
// Usage: node run_wasm_test.mjs <path to clang> [ball_tune|one_host]   (exit 0 = all passed)
import { execFileSync } from "node:child_process";
import { readFileSync, mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const clang = process.argv[2] ?? "clang";
const unit = process.argv[3] ?? "ball_tune";
const out = join(mkdtempSync(join(tmpdir(), "bt-")), "t.wasm");

execFileSync(clang, [
  "--target=wasm32", "-O1", "-nostdlib", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
  "-Wl,--no-entry", "-Wl,--export=run_tests", "-Wl,--allow-undefined",
  `-I${join(here, `../drivers/${unit}`)}`,
  join(here, `test_${unit}_logic.c`), join(here, `../drivers/${unit}/${unit}_logic.c`),
  "-o", out,
], { stdio: "inherit" });

// Without a C library, clang may still call memcpy/memset for struct copies.
let mem;
const bytes = () => new Uint8Array(mem.buffer);
const { instance } = await WebAssembly.instantiate(readFileSync(out), {
  env: {
    report_fail: (line, got, want) => console.log(`FAIL line ${line}: got ${got} want ${want}`),
    memcpy: (d, s, n) => (bytes().copyWithin(d, s, s + n), d),
    memset: (d, c, n) => (bytes().fill(c, d, d + n), d),
  },
});
mem = instance.exports.memory;
const failures = instance.exports.run_tests();
console.log(failures === 0 ? "all checks passed" : `${failures} check(s) failed`);
process.exit(failures === 0 ? 0 : 1);
