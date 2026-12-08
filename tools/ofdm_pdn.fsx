// pdn-soundmodem's own ofdm-fm-6k-fast modem, driven directly, for the interop runs (tools/ofdm_interop.sh):
//   dotnet fsi tools/ofdm_pdn.fsx render OUT.wav SEED COUNT   random frames as contiguous keyups, 48 kHz
//   dotnet fsi tools/ofdm_pdn.fsx decode IN.wav SEED COUNT    decode, count the frames that match
// The frames are the ones tests/test_ofdm.c's --render-random / --check make from the same seed (xorshift32).
#r "/root/pdn/pdn-soundmodem/tools/Packet.SoundModem.Samples/bin/Release/net10.0/Packet.SoundModem.dll"
#r "/root/pdn/pdn-soundmodem/tools/Packet.SoundModem.Samples/bin/Release/net10.0/M0LTE.Fec.dll"
#r "/root/pdn/pdn-soundmodem/tools/Packet.SoundModem.Samples/bin/Release/net10.0/M0LTE.FecLdpc.dll"
#r "/root/pdn/pdn-soundmodem/tools/Packet.SoundModem.Samples/bin/Release/net10.0/M0LTE.Dsp.dll"

open System
open Packet.SoundModem.Audio
open Packet.SoundModem.Modems

let args = fsi.CommandLineArgs |> Array.skip 1
let verb, path, seed, count = args.[0], args.[1], uint32 args.[2], int args.[3]
let lens = [| 16; 40; 100; 200; 300; 400; 23; 77; 150; 255 |]

let frames =
    let mutable s = seed
    let next () =
        s <- s ^^^ (s <<< 13)
        s <- s ^^^ (s >>> 17)
        s <- s ^^^ (s <<< 5)
        s
    [| for i in 0 .. count - 1 ->
        let f = Array.init lens.[i % lens.Length] (fun _ -> byte (next ()))
        f.[0] <- byte i
        f.[1] <- byte (i >>> 8)
        f |]

if verb = "render" then
    let modem = ModemCatalog.Create("ofdm-fm-6k-fast", 48000, fun _ -> ())
    let audio = Collections.Generic.List<float32>()
    audio.AddRange(Array.zeroCreate<float32> 9600)
    // keyups of three frames: TXDELAY 50 ms before the first, 30 ms (contiguous) before the others
    frames |> Array.iteri (fun i f ->
        audio.AddRange(modem.Modulate(ReadOnlySpan<byte>(f), (if i % 3 = 0 then 50 else 30)))
        if i % 3 = 2 then audio.AddRange(Array.zeroCreate<float32> 14400))
    audio.AddRange(Array.zeroCreate<float32> 9600)
    WavFile.WriteMono(path, ReadOnlySpan<float32>(audio.ToArray()), 48000)
    printfn "pdn rendered %d frames, %.1f s" count (float audio.Count / 48000.0)
else
    let got = Collections.Generic.HashSet<int>()
    let mutable other = 0
    let modem =
        ModemCatalog.Create("ofdm-fm-6k-fast", 48000, fun (f: byte[]) ->
            match frames |> Array.tryFindIndex (fun e -> e = f) with
            | Some i -> got.Add i |> ignore
            | None -> other <- other + 1)
    let struct (samples, rate) = WavFile.ReadMono(path)
    if rate <> 48000 then failwithf "%s is %d Hz, want 48000" path rate
    let mutable at = 0
    while at < samples.Length do
        let n = min 4800 (samples.Length - at)
        modem.Process(ReadOnlySpan<float32>(samples, at, n))
        at <- at + n
    modem.Process(ReadOnlySpan<float32>(Array.zeroCreate<float32> 48000))
    printfn "pdn decoded %d/%d frames (%d others)" got.Count count other
