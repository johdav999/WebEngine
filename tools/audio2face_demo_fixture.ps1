# Reproducible local speech/viseme fixture. This does not run NVIDIA inference.
$ErrorActionPreference = 'Stop'
$destination = Join-Path (Split-Path -Parent $PSScriptRoot) 'assets/facial-demo'
New-Item -ItemType Directory -Force -Path $destination | Out-Null
Add-Type -AssemblyName System.Speech
Add-Type -ReferencedAssemblies System.Speech -TypeDefinition @'
using System;
using System.IO;
using System.Text;
using System.Globalization;
using System.Speech.Synthesis;
using System.Speech.AudioFormat;
public static class FacialFixture {
  public static void Generate(string directory) {
    var frames = new StringBuilder("{\"time\":0,\"weights\":[0,0,0,0]}");
    double last = 0;
    using(var speech = new SpeechSynthesizer()) {
      speech.Rate = -1;
      speech.SetOutputToWaveFile(Path.Combine(directory,"welcome.wav"), new SpeechAudioFormatInfo(24000,AudioBitsPerSample.Sixteen,AudioChannel.Mono));
      speech.VisemeReached += (s,e) => {
        double time=e.AudioPosition.TotalSeconds;
        if(time<=last) time=last+0.00001;
        last=time;
        int v=e.Viseme;
        double jaw=v==0||v==21?0:(v==1||v==2||v==3||v==9||v==11?.85:.35);
        double round=v==7||v==8||v==10||v==14?.8:0;
        double smile=v==4||v==6?.45:0;
        frames.AppendFormat(CultureInfo.InvariantCulture,",{{\"time\":{0:F5},\"weights\":[{1:F3},{2:F3},{3:F3},0]}}",time,jaw,round,smile);
      };
      speech.Speak("Welcome to Web Engine. My face follows the sound of my voice. I can smile, pause, and start again.");
      speech.SetOutputToNull();
      File.WriteAllText(Path.Combine(directory,"provenance.txt"),"Speech and viseme fixture generated locally with Windows System.Speech voice: "+speech.Voice.Name+". Text authored for this demo. This fixture is not NVIDIA Audio2Face output. Character geometry is authored procedurally in examples/facial_demo.cpp.\n");
    }
    byte[] wav=File.ReadAllBytes(Path.Combine(directory,"welcome.wav"));
    int offset=12,size=0;
    while(offset+8<=wav.Length) {int n=BitConverter.ToInt32(wav,offset+4);if(Encoding.ASCII.GetString(wav,offset,4)=="data"){size=n;offset+=8;break;}offset+=8+n+(n&1);}
    if(size<=0)throw new Exception("Missing WAV samples");
    var pcm=new byte[size];Array.Copy(wav,offset,pcm,0,size);File.WriteAllBytes(Path.Combine(directory,"welcome.pcm"),pcm);
    double duration=size/48000.0;
    if(duration>last) frames.AppendFormat(CultureInfo.InvariantCulture,",{{\"time\":{0:F5},\"weights\":[0,0,0,0]}}",duration);
    File.WriteAllText(Path.Combine(directory,"welcome.face.json"),"{\"version\":1,\"channels\":[\"jawOpen\",\"mouthPucker\",\"mouthSmileLeft\",\"eyeBlinkLeft\"],\"duration\":"+duration.ToString("F5",CultureInfo.InvariantCulture)+",\"frames\":["+frames+"]}");
  }
}
'@
[FacialFixture]::Generate($destination)
# Some Windows voices report viseme positions in their internal synthesis format
# even when output is resampled. Normalize the fixture's event range to its actual
# PCM duration; this is a demonstration curve, not measured NVIDIA lip-sync output.
$clipPath = Join-Path $destination 'welcome.face.json'
$clip = Get-Content -LiteralPath $clipPath -Raw | ConvertFrom-Json
$lastTime = [double]$clip.frames[-1].time
if ($lastTime -gt $clip.duration) {
    foreach ($frame in $clip.frames) { $frame.time = [math]::Round($frame.time * $clip.duration / $lastTime, 6) }
    [IO.File]::WriteAllText($clipPath, ($clip | ConvertTo-Json -Depth 8 -Compress), [Text.UTF8Encoding]::new($false))
    Add-Content -LiteralPath (Join-Path $destination 'provenance.txt') -Value 'Viseme event times normalized to actual PCM duration because this voice reports its internal synthesis timeline. Demonstration curves, not measured lip-sync acceptance.'
}
Write-Output "Generated facial demo in $destination"
