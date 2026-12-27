/* Render-thread recording: copy only the explicit current capture. */
class RioMicCapture extends AudioWorkletProcessor {
  constructor(){super();this.buffer=new Float32Array(2048);this.offset=0;}
  process(inputs,outputs){
    const a=inputs[0]?.[0];const out=outputs[0]?.[0];if(out)out.fill(0);
    if(!a)return true;
    for(let pos=0;pos<a.length;){
      const count=Math.min(a.length-pos,this.buffer.length-this.offset);
      this.buffer.set(a.subarray(pos,pos+count),this.offset);this.offset+=count;pos+=count;
      if(this.offset===this.buffer.length){this.port.postMessage(this.buffer,[this.buffer.buffer]);this.buffer=new Float32Array(2048);this.offset=0;}
    }return true;
  }
}
registerProcessor('rio-mic-capture',RioMicCapture);
