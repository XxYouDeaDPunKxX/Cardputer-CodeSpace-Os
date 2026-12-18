"""Validate numeric device batches; preserve overlapping spans without CPU attribution.

Rows are independent exchanges within cut_us, not a transactional snapshot.
Only complete, ordered, loss-free, single-quality windows can be compared.
Phase/player/host confirmation and physical observations remain separate gates.
"""
import argparse
import json
from pathlib import Path
import re

TAGS=('MEDIA','VIDEO','AUDIO','PLAYBACK')
ROW=re.compile(r'\[(MEDIA|VIDEO|AUDIO|PLAYBACK)\] (.*)')


def phase_issues(device,host,*,quality,playback,microphone):
    """Check same-phase observations, never infer remote state from a request.

    Analysis must additionally require fresh observations after manual changes.
    These clocks are local; no cross-machine subtraction.
    """
    rows=device.get('rows',{});video=rows.get('VIDEO',{});audio=rows.get('AUDIO',{})
    speaker=rows.get('PLAYBACK',{});media=rows.get('MEDIA',{});remote=host.get('audio',{})
    issues=[]
    if not device.get('usable'):issues.append('device-window')
    if host.get('final') is not False or host.get('failure') is not None or host.get('observer_drops')!=0:issues.append('host-window')
    if not video.get('session') or video.get('session')!=host.get('session'):issues.append('session-mismatch')
    if not video.get('frame') or host.get('acked_frame',0)<video['frame']:issues.append('frame-unconfirmed')
    if host.get('q_applied')!=quality or host.get('video_quality_mask') not in (0,1<<quality):issues.append('host-quality')
    if video.get('f_quality_mask') not in (0,1<<quality):issues.append('device-quality')
    if host.get('cap_applied')!=0:issues.append('fps-limit')
    if speaker.get('negotiated')!=1 or remote.get('negotiated') is not True:issues.append('audio-negotiation')
    if speaker.get('playback')!=playback or remote.get('playback')!=playback or remote.get('active')!=playback:issues.append('playback-unconfirmed')
    if (media.get('wanted')!=microphone or audio.get('mic')!=microphone or audio.get('host')!=microphone
        or remote.get('wanted')!=microphone or remote.get('pcm_ready')!=microphone):issues.append('microphone-unconfirmed')
    if media.get('error')!=0:issues.append('audio-error')
    return issues


def read_batches(lines):
    result=[];current=None;previous=None
    def finish():
        nonlocal previous
        if current is None:return
        current['complete']=tuple(current['rows'])==TAGS and current.pop('order')==[1,2,3,4]
        if not current['complete']:current['issues'].append('incomplete-or-reordered')
        current['usable']=current['complete'] and not current['issues']
        result.append(current);previous=current
    for line in lines:
        match=ROW.search(line)
        if not match:continue
        tag,body=match.groups()
        try:
            fields=dict(part.split('=',1) for part in body.split())
            fields={key:(None if value=='unknown' else int(value)) for key,value in fields.items()}
            run,sequence,order,start,end,drops=(fields[key] for key in ('run','batch','row','start_us','end_us','drops'))
            if any(value is None or value<0 for value in (run,sequence,order,start,end,drops)):raise ValueError()
        except (ValueError,KeyError):
            if current is not None:current['issues'].append('malformed-row')
            continue
        if current is None or (run,sequence)!=(current['run'],current['batch']):
            finish()
            current=dict(run=run,batch=sequence,start_us=start,end_us=end,drops=drops,rows={},order=[],issues=[])
            if previous:
                if run!=previous['run']:current['issues'].append('session-reset')
                else:
                    if sequence!=(previous['batch']+1)&0xffffffff:current['issues'].append('batch-gap')
                    if start!=previous['end_us']:current['issues'].append('clock-discontinuity')
                    if drops<previous['drops']:current['issues'].append('drop-counter-reset')
                    if drops>previous['drops']:current['issues'].append('output-refused')
            elif drops:current['issues'].append('output-refused')
        if end<start:current['issues'].append('clock-regression')
        if (start,end)!=(current['start_us'],current['end_us']):current['issues'].append('inconsistent-cut')
        if tag in current['rows']:current['issues'].append('duplicate-row')
        if order!=TAGS.index(tag)+1:current['issues'].append('wrong-row-identity')
        if drops!=current['drops']:current['issues'].append('output-refused')
        current['drops']=max(current['drops'],drops)
        current['order'].append(order);current['rows'][tag]=fields
        if tag=='MEDIA' and fields.get('saves',0):current['issues'].append('settings-transition')
        if tag=='VIDEO':
            mask=fields.get('f_quality_mask',0)
            if mask is None or mask not in (0,1,2,4):current['issues'].append('mixed-quality')
    finish()
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture',type=Path);parser.add_argument('output',type=Path)
    args=parser.parse_args()
    with args.capture.open(encoding='utf-8',errors='replace') as source:rows=read_batches(source)
    args.output.write_text(json.dumps(dict(batches=rows),indent=2)+'\n',encoding='utf-8')
    print(f'{len(rows)} batches; {sum(row["usable"] for row in rows)} complete without detected loss/transition')


if __name__=='__main__':main()
