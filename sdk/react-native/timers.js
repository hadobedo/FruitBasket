// Run callbacks only when the host requests a frame. Never sleep in the UI loop.
var timers = new Map(), nextTimer = 1;
function scheduleTimer(fn, delay, interval, args) {
  const id = nextTimer++;
  timers.set(id,{fn,args,interval,at:Date.now()+Math.max(0,Number(delay)||0)});
  return id;
}
function setTimeout(fn,delay,...args){return scheduleTimer(fn,delay,0,args);}
function setInterval(fn,delay,...args){return scheduleTimer(fn,delay,Math.max(1,Number(delay)||0),args);}
function clearTimeout(id){timers.delete(id);}
function clearInterval(id){timers.delete(id);}
function requestAnimationFrame(fn){return setTimeout(()=>fn(Date.now()),16);}
function cancelAnimationFrame(id){clearTimeout(id);}
function runTimers(){
  const now=Date.now();
  for(const [id,t] of Array.from(timers)){
    if(t.at>now||!timers.has(id))continue;
    if(t.interval)t.at=now+t.interval;
    else timers.delete(id);
    t.fn(...t.args);
  }
}
