<?php
// Exercise the real WebAdmin pages and helpers with a COM test double.
define('IN_WEBADMIN', true);
require __DIR__ . '/../../hmailserver/source/WebAdmin/include/functions.php';
class FakeSettings {
    private array $values = [];
    public array $writes = [];
    public function __get($key) { return $this->values[$key] ?? ''; }
    public function __set($key,$value) { $this->writes[]=$key; $this->values[$key]=$value; }
    public function Logging() { return $this; }
    public function SetSMTPRelayerPassword($value) {}
}
class FakeApp { public function __construct(public $settings) {} public function Settings() { return $this->settings; } }
class FakeLanguage { public function String($value) { return $value; } }
$obLanguage = new FakeLanguage();
$_SESSION = ['session_adminlevel'=>2, 'session_csrf_token'=>'PCS-CSRF'];
function check($condition,$message) { if (!$condition) throw new Exception($message); }
function render($page,$post) {
    global $obBaseApp,$obLanguage;
    $_GET=[]; $_REQUEST=[]; $_POST=$post;
    ob_start(); include __DIR__.'/../../hmailserver/source/WebAdmin/hm_'.$page.'.php'; return ob_get_clean();
}
$settings = new FakeSettings(); $obBaseApp=new FakeApp($settings);
$html=render('smtp',['action'=>'save','SMTPPickupDirPath'=>'C:\\Pickup<script>','SMTPPickupDirEnabled'=>1]);
check($settings->SMTPPickupDirPath==='C:\\Pickup<script>' && $settings->SMTPPickupDirEnabled==1,'Pickup persistence');
check(array_search('SMTPPickupDirPath',$settings->writes)<array_search('SMTPPickupDirEnabled',$settings->writes),'Path before enable');
check(str_contains($html,'&lt;script&gt;'),'Escaped pickup path');
$html=render('logging',['action'=>'save','logenabled'=>1,'logimap'=>1,'logsendfetch'=>1,'logmetadatavalues'=>1]);
check($settings->LogSendFetch==1 && $settings->LogMetadataValues==1,'Logging flags persisted');
check(str_contains($html,'Log SEND FETCH') && str_contains($html,'Log METADATA values'),'Logging controls');
render('logging',['action'=>'save','logenabled'=>0]);
check($settings->LogSendFetch==1 && $settings->LogMetadataValues==1,'Disabled controls retain preference');
render('logging',['action'=>'save','logenabled'=>1,'logimap'=>1]);
check($settings->LogSendFetch==0 && $settings->LogMetadataValues==0,'Unchecked controls clear flags');
$html=render('imap',['action'=>'save','IMAPMetadataEnabled'=>1,'IMAPMetadataServerComment'=>'</textarea><script>alert(1)</script>','IMAPMetadataServerAdmin'=>'mailto:admin@example.test']);
check($settings->IMAPMetadataEnabled==1 && $settings->IMAPMetadataServerAdmin==='mailto:admin@example.test','METADATA settings persist');
check(!str_contains($html,'<script>alert(1)</script>'),'METADATA comment escaped');
check(str_contains($html,'PCS-CSRF'),'CSRF field retained');
echo "WebAdmin PCS load/save, escaping, CSRF field and logging preference checks passed.\n";
