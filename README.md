# Synapse

## System

This project was tested on Ubuntu 22.04 and 24.04. If you want to run on other OSes, we recommend you use a docker container: the `Dockerfile` at the root of the project installs the system packages, copies the project in and builds it (so `docker build` is the whole installation check), and `tools/dev/run_dev_container.sh` runs it with your checkout mounted over that copy (run `tools/deps/build_deps.sh` once in it).

## Setup

After cloning the repository, pull all the dependencies (configured as submodules):

<pre>
$ git submodule update --init --recursive
</pre>

### Installation

We now need to build and install all dependencies. We provide a couple of useful tools for this:

- `tools/deps/install_package_deps.sh`: install system package dependencies
- `tools/deps/build_deps.sh`: build project dependencies (DPDK, Z3, klee-uclibc, KLEE, nlohmann JSON)

Then build the NF library, `make -C dpdk-nfs lib`, and Synapse (see below).

You should only need to run each of these scripts *once*. If you are using our container script (`tools/dev/run_dev_container.sh`), notice that it already installs all the requires system package dependencies. Therefore, you need only run the `build_deps.sh` *once* inside the container.

`build_deps.sh` also downloads [Gurobi](https://www.gurobi.com) into `deps/gurobi1300` (the package is public). Synapse's build then decides which solver its placer uses: Gurobi when the package and a license file are found, Z3 otherwise (`-DENABLE_GUROBI=ON|OFF` forces it, e.g. `synapse/build-release.sh -DENABLE_GUROBI=OFF`). The license is yours to obtain (free for academics) and goes to `deps/gurobi1300/gurobi.lic` (register it with `tools/deps/add_gurobi_to_paths.sh deps/gurobi1300 deps/gurobi1300/gurobi.lic` if `build_deps.sh` already ran) or to `~/gurobi.lic`; rebuild Synapse after adding one.

After running `build_deps.sh`, a new file will appear on the project root directory: `paths.sh`. You should always source this file (`source paths.sh`) when working on this project, as it exports the relevant environmental variables.

**Useful tip**: this project makes heavy use of Graphviz to render BDDs, Execution Plans, and Search Spaces as graphs. All these Graphviz files are typically encoded as a `.dot` file. You can render these files [xdot](https://github.com/jrfonseca/xdot.py), which is installed during the setup phase.

### Building Synapse

Building Synapse is very simple:

<pre>
> cd synapse
synapse/> mkdir build && cd build
synapse/build/> cmake .. -GNinja
synapse/build/> ninja
</pre>

Or if you want to build with address sanitizer on for debugging:

<pre>
> cd synapse
synapse/> mkdir build && cd build
synapse/build/> cmake .. -GNinja -DENABLE_ADDRESS_SANITIZER=1 -DCMAKE_BUILD_TYPE=Debug
synapse/build/> ninja
</pre>

Or you can just use the available `synapse/build-release.sh` or `synapse/build-debug.sh` scripts, these will automate the steps shown above.
You can find all created binaries in `synapse/build/bin/`. Run the binaries with `--help` to show the help menu:

<pre>
synapse/build/> ./bin/synapse --help
Synapse
Usage: ./bin/synapse [OPTIONS]

Options:
  -h,--help                   Print this help message and exit
  --in TEXT REQUIRED          Input file for BDD deserialization.
  --out TEXT [.]              Output directory for every generated file.
  --name TEXT                 Synthesized filenames (without extensions) (defaults to "synapse-{nf}-{heuristic}-{seed}", then "-{profile}" if there is one).
  --config TEXT REQUIRED      Configuration file.
  --heuristic ENUM:value in {ds-pref-fcfscachedset->11,ds-pref-fcfscachedtable->10,ds-pref-cuckoo->9,ds-pref-hhtable->8,ds-pref-guardedmaptable->7,max-tput->4,greedy->3,gallium->2,max-controller->12,random->5,dfs->1,ds-pref-simple->6,bfs->0} OR {11,10,9,8,7,4,3,2,12,5,1,6,0} REQUIRED
                              Chosen heuristic.
  --profile TEXT              BDD profile file JSON.
  --seed UINT [2828706629]    Random seed.
  --peek UINT ...             Show each execution plan that has one of these ids when the search makes it.
  --force-decisions UINT ...  Force search to use these EPs.
  --no-reorder                Deactivate BDD reordering.
  --show-prof                 Show NF profiling.
  --show-ep                   Show winner Execution Plan.
  --show-ss                   Show the entire search space.
  --show-bdd                  Show the BDD of the solution, with its profile.
  --assert-integrity          Assert integrity of EPs during search.
  --pause-on-backtrack        Pause at each backtrack and show the plan that the search continues from.
  --walk TEXT Excludes: --walk-replay
                              Walk the search by hand: at every step with more than one child, show them and take a pick. Decisions are read from this file if it exists and appended to it. Combine with --pause-on-backtrack to stop where a pick dies.
  --walk-replay TEXT Excludes: --walk
                              Replay a recorded walk without prompting; stop, with the offered set dumped, at the first step it does not cover.
  --not-greedy                Don't stop on first solution.
  --allow-deadends            Continue the search from the next best plan when a plan reaches a dead end.
  --mispredictions-to-correct UINT:NONNEGATIVE [10] 
                              The throughput speculation mispredictions at a BDD node before the search lowers the score of the plans that still have this node to process. 0 disables the correction.
  --random-uniform-profile    Without --profile, use a uniform profile (the default is a random one).
  --skip-synthesis            Skip synthesis step (only search).
  --dry-run                   Print the arguments and stop.
</pre>

Here is a toy example of a Synapse execution:

<pre>
synapse/build/> ./bin/synapse --in ../../bdds/kvs.bdd --config ../../configs/tofino2-kvs.toml --heuristic max-tput --seed 0 --profile ../../profiles/kvs-f40000-c10000-zipf0_8.json --show-ep --show-ss --show-bdd --out . --name nf
</pre>

This will generate the following files:
- `nf.p4`: The switch data plane implementation portion of the offloaded solution.
- `nf.cpp`: The controller implementation.
- `nf-ep.dot`: The final Execution Plan rendered as a Graphviz graph.
- `nf-ss.dot`: The instantiated search space rendered as a Graphviz graph.
- `nf-bdd.dot`: The final solution's BDD rendered as a Graphviz graph.
- `nf.json`: The Synapse searh report (in JSON format).
- `nf.txt`: The Synapse search report (in human readable format).

## Generating BDDs

Synapse receives NFs encoded as BDDs as input (e.g. `bdds/fw.bdd`). We already pre-generated the BDDs for all NFs currently developed on this repository. This BDDs can be found in the `bdds` folder, and their corresponding DPDK implementations are in `dpdk-nfs`. To automatically regenerate these BDDs, source `paths.sh` and run `tools/generate_bdds.py` (all NFs by default, or `--nfs` to pick some).

However, if you want to build your own NFs and manually generate BDDs for them, you basically need to (1) develop the NF using our custom DPDK NF development library (passed on by [Vigor](https://github.com/vigor-nf/vigor)), (2) run it by an exhaustive symbolic execution engine, and (3) use Synapse to generate the BDD.

### Manualy running exhaustive symbolic execution (ESE)

To manually run ESE:

1. Navigate into the NF's directory
2. Run `make symbex` to manually generate all of the NF's call paths.

The NF's configuration parameters under ESE are inside the makefile on its directory. The final ESE results can be found inside the NF's directory, on a folder entitled `klee-last`. For each time you run ESE, a new `klee-out-{i}` is generated (with `{i}` depending on the number of times ESE was previously run). `klee-last` simply points to the latest `klee-out-{i}`.

Here is the example output of ESE run on the NOP NF:

<pre>
$ cd dpdk-nfs/fwd
$ make symbex
KLEE: output directory is "~/synapse-project/dpdk-nfs/fwd/klee-out-0"
KLEE: Using Z3 solver backend
KLEE: Deterministic allocator: Using quarantine queue size 8
KLEE: Deterministic allocator: globals (start-address=0x10000000000 size=4 GiB)
KLEE: Deterministic allocator: constants (start-address=0x11000000000 size=4 GiB)
KLEE: Deterministic allocator: heap (start-address=0x12000000000 size=16 GiB)
KLEE: Deterministic allocator: stack (start-address=0x18000000000 size=4 GiB)
KLEE: WARNING: undefined reference to function: klee_trace_ret
KLEE: WARNING ONCE: Alignment of memory from call "malloc" is not modelled. Using alignment of 8.

KLEE: done: total instructions = 418241
KLEE: done: completed paths = 3
KLEE: done: partially completed paths = 0
KLEE: done: generated tests = 3
        Command being timed: "klee --external-calls=none --dump-call-traces --pc-all-const-widths --kdalloc-globals-start-address=0x10000000000 --kdalloc-globals-size=4 --kdalloc-constants-start-address=0x11000000000 --kdalloc-constants-size=4 --kdalloc-heap-start-address=0x12000000000 --kdalloc-heap-size=16 --kdalloc-stack-start-address=0x18000000000 --kdalloc-stack-size=4 --solver-backend=z3 --exit-on-error --max-memory=750000 --search=dfs nf.bc --lcores=0 --no-shconf --no-telemetry -- --fwd-rule 0,1 --fwd-rule 1,0 ..."
        User time (seconds): 0.29
        Elapsed (wall clock) time (h:mm:ss or m:ss): 0:00.31
        Maximum resident set size (kbytes): 107208
        Exit status: 0
</pre>

## Building a BDD

Use one of Synapse's tools to generate the corresponding BDD:

<pre>
synapse/build/bin/> call-paths-to-bdd --out your-nf.bdd your-nf/klee-last/*.call_path
</pre>

If you want to visualize the generated BDD using Graphviz:

<pre>
synapse/build/bin/> bdd-visualizer --in your-nf.bdd --out your-nf.dot
</pre>

## Generating traces and profiles

Synapse uses profiling information to guide its search towards workload-optimized solutions. To automatically generate pcaps and corresponding NF profiling information across a variety of traffic profiles, we use the `tools/generate_profiles.py` script.

<pre>
generate_profiles.py --help
usage: generate_profiles.py [-h] --nfs {echo,fwd,fw,nat,kvs,psd,cl,pol,hhh,hyperloglog,smartcookie,meta4} [{echo,fwd,fw,nat,kvs,psd,cl,pol,hhh,hyperloglog,smartcookie,meta4} ...]
                            [--total-packets TOTAL_PACKETS [TOTAL_PACKETS ...]] [--rate RATE [RATE ...]] [--packet-size PACKET_SIZE [PACKET_SIZE ...]] [--total-flows TOTAL_FLOWS [TOTAL_FLOWS ...]]
                            [--zipf-params ZIPF_PARAMS [ZIPF_PARAMS ...]] [--churn CHURN [CHURN ...]] [--debug] [--max-concurrent-tasks MAX_CONCURRENT_TASKS] [--skip-pcap-generation]
                            [--skip-profiler-generation] [--show-cmds-output] [--show-cmds] [--show-execution-plan] [--dry-run] [--force] [--force-profile-stats] [--silence]

Profiler helper script. This will generate the pcaps and profiles for all the possible combinations of the provided parameters. Profiler dir: /home/fcp/synapse-project/profiles. Pcap dir:
/home/fcp/synapse-project/pcaps.

options:
  -h, --help            show this help message and exit
  --nfs {echo,fwd,fw,nat,kvs,psd,cl,pol,hhh,hyperloglog,smartcookie,meta4} [{echo,fwd,fw,nat,kvs,psd,cl,pol,hhh,hyperloglog,smartcookie,meta4} ...]
                        Target NFs to profile
  --total-packets TOTAL_PACKETS [TOTAL_PACKETS ...]
                        Total packets to send
  --rate RATE [RATE ...]
                        Rate (bps) to send packets at
  --packet-size PACKET_SIZE [PACKET_SIZE ...]
                        Packet size (bytes)
  --total-flows TOTAL_FLOWS [TOTAL_FLOWS ...]
                        Total flows to generate
  --zipf-params ZIPF_PARAMS [ZIPF_PARAMS ...]
                        Zipf parameters
  --churn CHURN [CHURN ...]
                        Churn rate (fpm)
  --debug               Enable debug mode (synapse runs much slower)
  --max-concurrent-tasks MAX_CONCURRENT_TASKS
                        Maximum number of concurrent tasks to run. If <= 0, uses number of CPU cores.
  --skip-pcap-generation
                        Skip pcap generation
  --skip-profiler-generation
                        Skip profiler generation
  --show-cmds-output    Show command output during execution
  --show-cmds           Show requested commands during execution
  --show-execution-plan
                        Show execution plan
  --dry-run
  --force               Force execution **of all tasks** even if files are already produced
  --force-profile-stats
                        Force regeneration of profile stats
  --silence             Silence all output except errors
</pre>

Running the script without arguments will, for each NF and *using all available cores*:
1. Synthesize a DPDK version of the NF that profiles its execution under a provided set of pcaps
2. Generate pcaps and profiling information for all combinations of churn values and skew (churn between 0 and 1M fpm, and skew parameter between 0 and 1.2). This can take a while depending on the NF an the number of cores.
3. Run the NF profiler against each workload.
4. Generate profiling reports, by default written to the `profiles` folder on the project root directory.

## Browsing the synthesized solutions

`tools/solutions_viewer/static` is a web page to browse the solutions in `synthesized`: compare their measured and predicted performance, what they use of the switch, and how long they took to find, filter them by NF, system, workload, and data structure, and explore their execution plan, BDD, and search space next to the code they became. It is a static site: the browser reads the solutions' files and draws their graphs itself, with Graphviz compiled to WebAssembly, so any static host that serves the repository can serve it.

It reads an index of the solutions, `tools/solutions_viewer/static/solutions.json`. `tools/view_solutions.py` serves the page, and writes the index again each time the page is loaded, so the page always shows the solutions as they are. `tools/build_solutions_page.py` writes the index without serving the page; commit the index with any change to `synthesized` or the evaluation's data.

```bash
$ ./tools/view_solutions.py                               # only from this machine, at http://127.0.0.1:8000
$ ./tools/view_solutions.py --host 0.0.0.0 --port 8080    # from other machines in the network too
```

With `--host 0.0.0.0` anyone who can reach this machine can read the solutions.
