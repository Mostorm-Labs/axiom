const {contextBridge,ipcRenderer}=require('electron');
contextBridge.exposeInMainWorld('acceptance',{
 append:row=>ipcRenderer.send('acceptance:record',row),
 save:data=>ipcRenderer.invoke('acceptance:save',data),
 ready:state=>ipcRenderer.send('acceptance:ready',state)
});
