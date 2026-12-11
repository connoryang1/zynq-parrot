# Predicting the lwIP binding crossover on a new guest

Ordinary IPC won every new FPGA boot at four and five calls per binding. Protected RPC won every boot at ten. At six calls, the model predicted a protected win of 10,107 cycles over 120 calls. The median measured difference was 2,580 cycles in favor of ordinary IPC, or 0.024%. Protected RPC won one of the three boots at this interval. The prediction identified the transition region, and the sign close to break-even varied across boots.

| Calls per binding | Predicted winner | Protected cycles relative to IPC, median | Boot winners |
|---:|---|---:|---|
| 4 | IPC | 0.955% more | IPC on 3/3 |
| 5 | IPC | 0.377% more | IPC on 3/3 |
| 6 | Protected | 0.024% more | IPC on 2/3 |
| 10 | Protected | 0.690% fewer | Protected on 3/3 |

The three boots completed 46,080 checked echoes across both routes. Run `python3 ../summarize.py --crossover cross?.log.gz` for the [paired cycles](cycles.csv) and `python3 compare.py` for the [forecast comparison](validation.csv). [Board session](board.log)

We ran 60 calls of 16 ready packets per pass and renew the protected service after four, five, six or ten calls. Each interval divides 60 exactly. Ordinary IPC and protected RPC each ran two passes per interval per boot. The primary comparison is the median across three FPGA boots of protected minus ordinary total cycles pooled over the two passes. A negative difference favors protected RPC. The timer includes binding, unbinding, packet preparation and reply verification. The forecast uses only the two endpoint schedules (two and sixteen calls per binding) of the earlier UDP guest. The eight-call measurement and the new guest measurements do not enter the fit. [Forecast](forecast.csv) · [Calculation](predict.py)

For reproduction, apply [guest.patch](guest.patch) after the [fixed-width reuse guest](../README.md) and use its build and packaging settings. The new test stores the 60 timing records in a static array outside the guest stack. The NBF SHA-256 is `8d5e840f13d489079f3aa9b5fb845dce2f259d7b32ebeb421f1cadf93101198f`. Schedule order is four, five, six, ten on each boot, with ordinary/protected/protected/ordinary passes within a schedule. Packet generation, service route, payload, checksums and sequence are checked per echo. Worker creation, console output and physical networking lie outside the measured loop. Each comparison is between transports within this binary. The [prerun forecast commit](https://github.com/connoryang1/zynq-parrot/blob/3f152b6e4cb58ecf5e2c28f8a02fd64150620412/sel4/results/network-packet-costs/bursts/reuse/crossover/forecast.csv) preceded the FPGA session.
