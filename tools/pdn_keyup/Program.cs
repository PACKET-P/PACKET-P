// pdn_keyup FRAMES.txt OUT.f32: pdn-soundmodem's audio for key-ups of several frames, as its transmitter sends them
// (SoundModemChannel: the first frame of a key-up after TXDELAY, each further one after a 30 ms token preamble, each
// frame modulated on its own and the pieces written back to back). FRAMES.txt: one AX.25 frame in hex a line, a blank
// line after each key-up (tests/test_qpsk_channel keyframes). OUT.f32: for each key-up an int32 sample count, then
// the samples, float32 at the modem's 12 kHz.
using Packet.SoundModem.Modems;

int txDelay = args.Length > 2 ? int.Parse(args[2]) : 300;
var modem = QpskModem.Qpsk3600(12000, _ => { });
using var output = new BinaryWriter(File.Create(args[1]));
var keyup = new List<float>();
int frames = 0, keyups = 0;

void Flush()
{
    if (frames == 0)
    {
        return;
    }

    output.Write(keyup.Count);
    foreach (float s in keyup)
    {
        output.Write(s);
    }

    keyup.Clear();
    frames = 0;
    keyups++;
}

foreach (string line in File.ReadLines(args[0]))
{
    string hex = line.Trim();
    if (hex.Length == 0)
    {
        Flush();
        continue;
    }

    keyup.AddRange(modem.Modulate(Convert.FromHexString(hex), frames == 0 ? txDelay : 30));
    frames++;
}

Flush();
Console.WriteLine($"{keyups} key-ups");
