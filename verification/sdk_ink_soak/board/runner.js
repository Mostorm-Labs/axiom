import React from 'react';
import {View,Text,SafeAreaView} from 'react-native';
import {exercise, sleep, waitUntil} from './scenario';

// The public Demo renders the real surface. Only the test owns this controller's lifetime.
export function makeRunner(Demo, create, platform, bridge) {
  return function BoardSoak() {
    const [board,setBoard] = React.useState(null);
    const [label,setLabel] = React.useState('Axiom · preparing');
    const fault = React.useRef('');
    const onError = React.useCallback(error => {
      if (error) fault.current = String(error);
    },[]);
    React.useEffect(() => {
      let epoch = 0, current, alive = true;
      const check = () => {
        if (!alive) throw Error('host unmounted');
        if (fault.current) throw Error(fault.current);
      };
      async function open(options) {
        check();
        const old = current;
        // Disconnect the Web resize observer while its old mount still has dimensions.
        if (old && platform==='web') await old.close();
        // Automated strokes must not take over the S65 display.
        const preview = platform === 'android' ? {androidInkPreview:{refreshStrategy:'surface'}} : {};
        current = await create({...options,...preview,permission:'localSingleUser',onError});
        setBoard({controller:current,epoch:++epoch});
        await waitUntil('mount',async()=>{
          check();
          try {return (await current.readState()).surface.available;}
          catch(e) {if (e.code !== 'NOT_ATTACHED') throw e;}
        },30000);
        await sleep(300);
        if (old && platform!=='web') await old.close();
        check();
        return current;
      }
      async function run() {
        try {
          const config = await bridge.config();
          await exercise({config, platform, open, check, progress:setLabel,
            close:async()=>{
              if (platform==='web') await current.close();
              setBoard(null);
              await sleep(180);
              if (platform!=='web') await current.close();
              current=null;
            },bridge});
        } catch(e) {
          setLabel(String(e));
          if (current) await current.close().catch(()=>{});
        }
      }
      run();
      return () => {alive=false;};
    },[]);
    return <SafeAreaView style={{flex:1,backgroundColor:'#f4f7fb'}}>
      <View style={{padding:8}}><Text numberOfLines={2} style={{color:'#124457'}}>{label}</Text></View>
      <View style={{flex:1}}>{board && <Demo key={board.epoch} controller={board.controller}
        error={fault.current} setError={onError}/>}</View>
    </SafeAreaView>;
  };
}
