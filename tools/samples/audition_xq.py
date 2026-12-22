"""Build a local listening page from perceptual_xq.py output and original WAVs."""
import csv
import json
from pathlib import Path
import shutil
import sys


def export(root, out):
    out.mkdir(parents=True, exist_ok=True)
    shutil.copy(root / 'perceptual.csv', out)
    notes = {}
    with (root / 'perceptual.csv').open() as f:
        for r in csv.DictReader(f):
            zone = r['zone'].zfill(2)
            note = notes.setdefault(zone, dict(zone=zone, bank=r['bank'], midi=r['midi']))
            note[r['codec']] = {k: float(r[k]) for k in r if k.startswith('nmr_') or
                                (k in ('mos', 'snr', 'vs_current') and r[k])}
    for zone in notes:
        for key in ('ref', 'mu', 'x5', 'x4'):
            shutil.copy(root / f'{zone}-engine-{key}.wav', out)
    (out / 'index.html').write_text(PAGE.replace('NOTES_JSON', json.dumps(list(notes.values()))))


PAGE = """<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width, initial-scale=1">
<title>G1 · Listening test</title>
<style>
body{background:#12171f;color:#f2f6fc;font:16px/1.5 system-ui;max-width:760px;margin:4% auto;padding:0 18px}
section{padding:18px;background:#1d2634;border-radius:14px;margin:16px 0}
button,select{background:#2a384b;color:inherit;padding:10px 14px;border:1px solid #53637b;border-radius:9px;
font:inherit;margin:4px 2px;max-width:100%;cursor:pointer}button.on{background:#97edd3;color:#132b2c}
button:disabled{opacity:.5}p,small{color:#bdcada}b,a{color:#97edd3}h2{margin:0 0 10px}
td,th{padding:5px;text-align:right}td:first-child,th:first-child{text-align:left}table{width:100%}
</style>
<b>G1 / SAMPLE AUDITION</b><h1>Can you hear the difference?</h1>
<p>55 notes rendered through G1 at velocity 108. Each note uses one gain across all versions.
Start with headphones at a comfortable volume. The highest-risk notes appear first.</p>
<select id="codec" aria-label="Candidate"><option value=x5>5-bit XQ</option><option value=x4>4-bit XQ</option></select>
<select id="sort" aria-label="Rank by"><option value=mos>Lowest ViSQOL vs reference</option>
<option value=vs_current>Lowest ViSQOL vs current</option><option value=nmr_full>Highest masking risk</option>
<option value=nmr_attack>Highest attack risk</option><option value=nmr_body>Highest body risk</option>
<option value=nmr_tail>Highest release risk</option><option value=snr>Lowest SNR</option></select>
<br><select id="note" aria-label="Note"></select>
<section><h2>Blind comparison</h2>
<p>X is randomly A or B. Replay as needed, then guess. A new X is drawn after each guess.</p>
<button data-play=mu>▶ A · Current</button><button data-play=candidate id="b"></button><button data-play=x>▶ X</button>
<button id="stop">■ Stop</button> <label><input id="repeat" type=checkbox> Loop</label>
<p><button id="aGuess">X is A</button><button id="bGuess">X is B</button> <b id="score" aria-live=polite></b></p>
<button data-play=ref>▶ Uncompressed reference</button>
</section>
<details><summary>Show measurements</summary>
<table><thead><tr><th>Codec</th><th>ViSQOL</th><th>NMR dB</th><th>SNR dB</th></tr></thead><tbody></tbody></table>
<p id="direct"></p>
<p>Higher ViSQOL and SNR are better. Lower NMR is better. NMR here is an approximate masking screen:
95th percentile of each frame’s worst band, not a calibrated audibility threshold. Attack: first 120 ms;
release: after 1.52 s. ViSQOL uses mono 48 kHz, three repeats. Playback uses the original stereo WAVs.</p>
<a href="perceptual.csv" download>Download scores</a></details>
<script>
const notes=NOTES_JSON, $=id=>document.getElementById(id), audio=new Audio();
const codec=$('codec'), sort=$('sort'), note=$('note');
let x, total, right;
function stopAudio(){audio.pause();document.querySelectorAll('.on').forEach(el=>el.classList.remove('on'))}
function draw(){x=Math.random()<.5?'mu':codec.value;$('aGuess').disabled=$('bGuess').disabled=true}
function reset(){
 stopAudio();draw();right=total=0;$('score').textContent='';$('b').textContent='▶ B · '+codec.selectedOptions[0].text;
 const n=notes.find(n=>n.zone===note.value);
 document.querySelector('tbody').innerHTML=['mu','x5','x4'].map((k,i)=>`<tr><td>${['Current','5-bit','4-bit'][i]}</td>
 <td>${n[k].mos.toFixed(3)}</td><td>${n[k].nmr_full.toFixed(1)}</td><td>${n[k].snr.toFixed(1)}</td></tr>`).join('');
 $('direct').textContent='ViSQOL of B relative to A: '+n[codec.value].vs_current.toFixed(3);
}
function rank(){
 const k=sort.value,c=codec.value;
 notes.sort((a,b)=>(a[c][k]-b[c][k])*(k.startsWith('nmr')?-1:1));
 note.replaceChildren(...notes.map((n,i)=>new Option(`${i+1}. ${n.bank} · MIDI ${n.midi}`,n.zone)));
 reset();
}
function guess(answer){
 stopAudio();total++;const ok=answer===x;if(ok)right++;
 $('score').textContent=(ok?'Correct':'Incorrect')+` · ${right}/${total} correct`;draw();
}
$('aGuess').onclick=()=>guess('mu');$('bGuess').onclick=()=>guess(codec.value);
audio.onended=stopAudio;$('stop').onclick=stopAudio;$('repeat').onchange=()=>audio.loop=$('repeat').checked;
document.querySelectorAll('[data-play]').forEach(btn=>btn.onclick=async()=>{
 stopAudio();const k=btn.dataset.play;
 audio.src=`${note.value}-engine-${k==='x'?x:k==='candidate'?codec.value:k}.wav`;
 btn.classList.add('on');
 try{await audio.play();if(k==='x')$('aGuess').disabled=$('bGuess').disabled=false}
 catch(e){if(e.name!=='AbortError')$('score').textContent='Playback failed: '+e.message}
});
codec.onchange=sort.onchange=rank;note.onchange=reset;rank();
</script>"""


if __name__ == '__main__':
    export(Path(sys.argv[1]), Path(sys.argv[2]))
