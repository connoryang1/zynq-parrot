# Two daily reports per isolated parser worker

Protected RPC used **1.06% fewer full-lifetime cycles** than ordinary seL4 IPC at the median across six FPGA boots. Savings ranged from 1.01% to 1.13%. Two events per call gave both paths their fastest complete lifetime on every boot. Each worker processed 128 distinct earthquake records in 64 parser calls, with one initialization and one close. Setup, oracle checks and teardown are included.

At that batch size the processing loop saved a median 212,070 cycles. The protected path cost an extra 119,970 cycles outside the loop. The median paired saving over the whole lifetime was 92,200 cycles. Medians were computed independently.

The earlier [one-report run](../../README.md) slightly favored ordinary IPC. The [eight-report run](../README.md) favored protected RPC by 2.88%. The new two-report and eight-report guests have identical kernel, worker binary and complete eight-day fixture. Their client binaries differ to select how many days to process. The one-report guest used a smaller fixture. These measurements apply to the tested parser, batching and inputs on one FPGA.

Prepare the public-API guest with --reports 2 --distinct-days. To reproduce the paired comparison, run the event_report/check_fpga.py script with --reports 2 and the six twoday logs in rotation order. [All measured cycles](fpga.csv) · [Paired differences](summary.txt) · [Guest identities](images.json) · [Board session](board.log)
